/*
 * second_chance.c - Second Chance (Clock) replacement.
 *
 *            hand
 *             v
 *   slot:  [0:A r=1] [1:B r=0] [2:C r=1]      (slot 2 wraps around to slot 0)
 *
 *  - Every access sets the entry's reference bit to 1 (no list reordering).
 *  - To evict, look at the slot under the hand:
 *        ref_bit == 1 -> clear it to 0 ("second chance") and advance the hand
 *        ref_bit == 0 -> evict this entry, put the new one here, advance the hand
 *  - The hand moves with  hand = (hand + 1) % capacity,  so it wraps around.
 *  - If every bit is 1, one full sweep clears them all and the slot where the
 *    sweep started is evicted, so the loop always ends within capacity+1 steps.
 *  Entries used recently survive one sweep, which approximates LRU using only
 *  one bit per entry instead of an exact ordering.
 */
#include <stdlib.h>
#include <string.h>
#include "second_chance.h"

static void remove_slot(SecondChanceCache *cache, SCSlot *slot)
{
    ht_remove(cache->table, slot->key);
    free(slot->value);
    slot->value = NULL;
    slot->in_use = 0;
    slot->ref_bit = 0;
    cache->size--;
}

/* Run the clock until a slot with reference bit 0 is found; evict it and return it. */
static SCSlot *clock_sweep(SecondChanceCache *cache)
{
    while (1) {
        SCSlot *slot = &cache->slots[cache->hand];
        if (slot->ref_bit == 1) {
            trace_add(cache->trace, "SECOND CHANCE: hand at slot %d ('%s') ref 1 -> 0, hand advances",
                      cache->hand, slot->key);
            slot->ref_bit = 0;
            cache->hand = (cache->hand + 1) % cache->capacity;   /* circular move */
        } else {
            trace_add(cache->trace, "EVICT: hand at slot %d ('%s') has ref 0 -> evicted",
                      cache->hand, slot->key);
            remove_slot(cache, slot);
            cache->hand = (cache->hand + 1) % cache->capacity;   /* move past the new entry */
            return slot;
        }
    }
}

SecondChanceCache *sc_create(int capacity)
{
    SecondChanceCache *cache = calloc(1, sizeof(SecondChanceCache));
    if (cache == NULL)
        return NULL;
    cache->capacity = capacity;
    cache->slots = calloc(capacity, sizeof(SCSlot));
    cache->table = ht_create(capacity * 2);
    if (cache->slots == NULL || cache->table == NULL) {
        free(cache->slots);
        ht_free(cache->table);
        free(cache);
        return NULL;
    }
    return cache;
}

int sc_get(SecondChanceCache *cache, const char *key, double now, const char **value_out)
{
    SCSlot *slot = ht_get(cache->table, key);
    if (slot == NULL) {
        trace_add(cache->trace, "MISS: '%s' not found in the hash table", key);
        return RESULT_MISS;
    }
    if (is_expired(slot->expire_at, now)) {
        trace_add(cache->trace, "EXPIRED: '%s' passed its TTL; slot %d freed",
                  key, (int)(slot - cache->slots));
        remove_slot(cache, slot);
        return RESULT_EXPIRED;
    }
    slot->ref_bit = 1;                      /* remember that it was used recently */
    trace_add(cache->trace, "HIT: '%s' in slot %d, reference bit set to 1",
              key, (int)(slot - cache->slots));
    *value_out = slot->value;
    return RESULT_HIT;
}

/* Returns 1 if an entry was evicted, 0 if not, -1 on allocation failure. */
int sc_put(SecondChanceCache *cache, const char *key, const char *value, double expire_at)
{
    char *value_copy = copy_string(value);
    if (value_copy == NULL)
        return -1;

    SCSlot *slot = ht_get(cache->table, key);
    if (slot != NULL) {                     /* key exists: update and mark as used */
        free(slot->value);
        slot->value = value_copy;
        slot->expire_at = expire_at;
        slot->ref_bit = 1;
        trace_add(cache->trace, "UPDATE: '%s' value replaced, reference bit set to 1", key);
        return 0;
    }

    int evicted = 0;
    if (cache->size < cache->capacity) {    /* use an empty slot before evicting */
        for (int i = 0; i < cache->capacity; i++) {
            if (!cache->slots[i].in_use) {
                slot = &cache->slots[i];
                break;
            }
        }
    } else {
        slot = clock_sweep(cache);
        evicted = 1;
    }

    if (slot == NULL || !ht_put(cache->table, key, slot)) {     /* no free slot / no memory */
        free(value_copy);
        return -1;
    }
    copy_key(slot->key, key);
    slot->value = value_copy;
    slot->expire_at = expire_at;
    slot->ref_bit = 1;                      /* new entries start with ref bit 1 */
    slot->in_use = 1;
    cache->size++;
    trace_add(cache->trace, "INSERT: '%s' placed in slot %d with ref 1 (hand now at slot %d)",
              key, (int)(slot - cache->slots), cache->hand);
    return evicted;
}

int sc_delete(SecondChanceCache *cache, const char *key)
{
    SCSlot *slot = ht_get(cache->table, key);
    if (slot == NULL)
        return 0;
    remove_slot(cache, slot);
    trace_add(cache->trace, "DELETE: '%s' removed, slot freed", key);
    return 1;
}

void sc_clear(SecondChanceCache *cache)
{
    for (int i = 0; i < cache->capacity; i++)
        free(cache->slots[i].value);
    memset(cache->slots, 0, cache->capacity * sizeof(SCSlot));
    ht_clear(cache->table);
    cache->size = 0;
    cache->hand = 0;
}

void sc_free(SecondChanceCache *cache)
{
    if (cache == NULL)
        return;
    sc_clear(cache);
    free(cache->slots);
    ht_free(cache->table);
    free(cache);
}

/* Which slot the next sweep would evict, WITHOUT changing anything: the first
 * slot with ref 0 starting at the hand; if every bit is 1, the sweep clears
 * them all and comes back to the hand's own slot. */
static int next_victim_slot(SecondChanceCache *cache)
{
    for (int k = 0; k < cache->capacity; k++) {
        int i = (cache->hand + k) % cache->capacity;
        if (cache->slots[i].ref_bit == 0)
            return i;
    }
    return cache->hand;
}

/* Fill `out` with every slot in circular-array order (empty slots included). */
int sc_snapshot(SecondChanceCache *cache, EntryInfo *out, int max)
{
    int count = 0;
    int victim = cache->size == cache->capacity ? next_victim_slot(cache) : -1;
    for (int i = 0; i < cache->capacity && count < max; i++) {
        SCSlot *slot = &cache->slots[i];
        EntryInfo *info = &out[count++];
        memset(info, 0, sizeof(EntryInfo));
        info->slot = i;
        if (!slot->in_use)
            continue;
        copy_key(info->key, slot->key);
        info->value = slot->value;
        info->expire_at = slot->expire_at;
        info->ref_bit = slot->ref_bit;
        info->bucket = ht_bucket(cache->table, slot->key);
        info->in_use = 1;
        info->next_victim = (i == victim);
    }
    return count;
}

long long sc_memory_bytes(SecondChanceCache *cache)
{
    return (long long)sizeof(SecondChanceCache)
         + (long long)cache->capacity * sizeof(SCSlot)
         + ht_memory_bytes(cache->table);
}
