/*
 * lfu.c - Least Frequently Used (LFU) replacement.
 *
 *  entries[]:  [A f=3 t=7] [B f=1 t=2] [C f=1 t=5] [ empty ]
 *
 *  - The hash table maps key -> entry, so lookups are O(1) on average.
 *  - Each entry counts how often it was used (frequency) and when it was last
 *    used (last_used, a logical clock that increases on every access).
 *  - To evict we scan all entries (O(capacity)) for the smallest frequency;
 *    ties are broken by the smallest last_used (least recently used).
 *    In the example above B and C both have f=1, B was used earlier -> evict B.
 *  We deliberately use a simple linear scan instead of O(1) frequency buckets.
 *
 *  Optional aging: standard LFU never forgets. A key used 1000 times last
 *  hour keeps its high count and blocks newer hot keys ("cache pollution").
 *  With aging_interval = N, every N lookups all counts are halved (minimum 1),
 *  so old popularity fades away while the relative order is mostly kept.
 */
#include <stdlib.h>
#include <string.h>
#include "lfu.h"

/* Free an entry's value and mark its slot empty. */
static void remove_entry(LFUCache *cache, LFUEntry *entry)
{
    ht_remove(cache->table, entry->key);
    free(entry->value);
    entry->value = NULL;
    entry->in_use = 0;
    entry->frequency = 0;
    cache->size--;
}

/* Linear scan: lowest frequency wins, ties go to the least recently used. */
static LFUEntry *find_victim(LFUCache *cache)
{
    LFUEntry *victim = NULL;
    for (int i = 0; i < cache->capacity; i++) {
        LFUEntry *entry = &cache->entries[i];
        if (!entry->in_use)
            continue;
        if (victim == NULL
            || entry->frequency < victim->frequency
            || (entry->frequency == victim->frequency && entry->last_used < victim->last_used))
            victim = entry;
    }
    return victim;
}

/* How many entries share the given frequency (used to explain tie-breaks). */
static int count_with_frequency(LFUCache *cache, long long frequency)
{
    int count = 0;
    for (int i = 0; i < cache->capacity; i++)
        if (cache->entries[i].in_use && cache->entries[i].frequency == frequency)
            count++;
    return count;
}

/* Called on every lookup. When aging is on, halve all frequencies every N lookups. O(capacity). */
static void maybe_age(LFUCache *cache)
{
    if (cache->aging_interval <= 0)
        return;                                     /* standard LFU: no aging */
    cache->lookups_since_aging++;
    if (cache->lookups_since_aging < cache->aging_interval)
        return;

    cache->lookups_since_aging = 0;
    cache->agings++;
    for (int i = 0; i < cache->capacity; i++) {
        LFUEntry *entry = &cache->entries[i];
        if (entry->in_use) {
            entry->frequency = entry->frequency / 2;
            if (entry->frequency < 1)
                entry->frequency = 1;               /* never below 1 */
        }
    }
    trace_add(cache->trace, "AGING: all frequencies halved (minimum 1) after %d lookups",
              cache->aging_interval);
}

LFUCache *lfu_create(int capacity)
{
    LFUCache *cache = calloc(1, sizeof(LFUCache));
    if (cache == NULL)
        return NULL;
    cache->capacity = capacity;
    cache->entries = calloc(capacity, sizeof(LFUEntry));   /* all slots start empty */
    cache->table = ht_create(capacity * 2);
    if (cache->entries == NULL || cache->table == NULL) {
        free(cache->entries);
        ht_free(cache->table);
        free(cache);
        return NULL;
    }
    return cache;
}

int lfu_get(LFUCache *cache, const char *key, double now, const char **value_out)
{
    maybe_age(cache);
    LFUEntry *entry = ht_get(cache->table, key);
    if (entry == NULL) {
        trace_add(cache->trace, "MISS: '%s' not found in the hash table", key);
        return RESULT_MISS;
    }
    if (is_expired(entry->expire_at, now)) {
        trace_add(cache->trace, "EXPIRED: '%s' passed its TTL; slot freed", key);
        remove_entry(cache, entry);
        return RESULT_EXPIRED;
    }
    entry->frequency++;
    entry->last_used = ++cache->tick;
    trace_add(cache->trace, "HIT: '%s' frequency %lld -> %lld, last used at t=%lld",
              key, entry->frequency - 1, entry->frequency, entry->last_used);
    *value_out = entry->value;
    return RESULT_HIT;
}

/* Returns 1 if an entry was evicted, 0 if not, -1 on allocation failure. */
int lfu_put(LFUCache *cache, const char *key, const char *value, double expire_at)
{
    char *value_copy = copy_string(value);
    if (value_copy == NULL)
        return -1;

    LFUEntry *entry = ht_get(cache->table, key);
    if (entry != NULL) {                    /* key exists: update and count the use */
        free(entry->value);
        entry->value = value_copy;
        entry->expire_at = expire_at;
        entry->frequency++;
        entry->last_used = ++cache->tick;
        trace_add(cache->trace, "UPDATE: '%s' value replaced, frequency now %lld",
                  key, entry->frequency);
        return 0;
    }

    int evicted = 0;
    if (cache->size == cache->capacity) {
        entry = find_victim(cache);
        if (entry == NULL) {                /* only if capacity were 0; never in valid use */
            free(value_copy);
            return -1;
        }
        int ties = count_with_frequency(cache, entry->frequency);
        if (ties > 1)
            trace_add(cache->trace, "TIE: %d entries have the lowest frequency %lld; "
                      "least recently used one is chosen", ties, entry->frequency);
        trace_add(cache->trace, "EVICT: '%s' (frequency %lld, last used t=%lld) from slot %d",
                  entry->key, entry->frequency, entry->last_used, (int)(entry - cache->entries));
        remove_entry(cache, entry);         /* the victim's slot is reused below */
        evicted = 1;
    } else {
        for (int i = 0; i < cache->capacity; i++) {   /* find the first empty slot */
            if (!cache->entries[i].in_use) {
                entry = &cache->entries[i];
                break;
            }
        }
    }

    if (entry == NULL || !ht_put(cache->table, key, entry)) {   /* no free slot / no memory */
        free(value_copy);
        return -1;
    }
    copy_key(entry->key, key);
    entry->value = value_copy;
    entry->expire_at = expire_at;
    entry->frequency = 1;                   /* a new key has been used once */
    entry->last_used = ++cache->tick;
    entry->in_use = 1;
    cache->size++;
    trace_add(cache->trace, "INSERT: '%s' stored in slot %d with frequency 1",
              key, (int)(entry - cache->entries));
    return evicted;
}

int lfu_delete(LFUCache *cache, const char *key)
{
    LFUEntry *entry = ht_get(cache->table, key);
    if (entry == NULL)
        return 0;
    remove_entry(cache, entry);
    trace_add(cache->trace, "DELETE: '%s' removed, slot freed", key);
    return 1;
}

void lfu_clear(LFUCache *cache)
{
    for (int i = 0; i < cache->capacity; i++)
        free(cache->entries[i].value);              /* free(NULL) is safe */
    memset(cache->entries, 0, cache->capacity * sizeof(LFUEntry));
    ht_clear(cache->table);
    cache->size = 0;
    cache->tick = 0;
    cache->lookups_since_aging = 0;
    cache->agings = 0;
}

void lfu_free(LFUCache *cache)
{
    if (cache == NULL)
        return;
    lfu_clear(cache);
    free(cache->entries);
    ht_free(cache->table);
    free(cache);
}

/* Fill `out` with every slot (including empty ones), in array order. */
int lfu_snapshot(LFUCache *cache, EntryInfo *out, int max)
{
    int count = 0;
    LFUEntry *victim = cache->size == cache->capacity ? find_victim(cache) : NULL;
    for (int i = 0; i < cache->capacity && count < max; i++) {
        LFUEntry *entry = &cache->entries[i];
        EntryInfo *info = &out[count++];
        memset(info, 0, sizeof(EntryInfo));
        info->slot = i;
        if (!entry->in_use)
            continue;
        copy_key(info->key, entry->key);
        info->value = entry->value;
        info->expire_at = entry->expire_at;
        info->frequency = entry->frequency;
        info->last_used = entry->last_used;
        info->bucket = ht_bucket(cache->table, entry->key);
        info->in_use = 1;
        info->next_victim = (entry == victim);
    }
    return count;
}

long long lfu_memory_bytes(LFUCache *cache)
{
    return (long long)sizeof(LFUCache)
         + (long long)cache->capacity * sizeof(LFUEntry)
         + ht_memory_bytes(cache->table);
}
