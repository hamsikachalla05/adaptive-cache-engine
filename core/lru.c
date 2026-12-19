/*
 * lru.c - Least Recently Used (LRU) replacement.
 *
 *  head <-> [MRU] <-> ... <-> [LRU] <-> tail        (head/tail are dummy nodes)
 *
 *  - The hash table maps key -> node, so a node is found in O(1) average time.
 *  - The doubly linked list keeps nodes in recency order. Because each node
 *    knows its prev and next, it can be unlinked and moved to the front in O(1).
 *  - On a hit the node moves to the front; when full, the node before `tail`
 *    (the least recently used one) is evicted.
 *  The dummy head/tail nodes mean there is never a NULL neighbour to check.
 */
#include <stdlib.h>
#include <string.h>
#include "lru.h"

/* Unlink a node: its two neighbours now point at each other. O(1). */
static void list_remove(LRUNode *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
}

/* Insert a node just after the dummy head = most recently used position. O(1). */
static void list_push_front(LRUCache *cache, LRUNode *node)
{
    node->prev = cache->head;
    node->next = cache->head->next;
    cache->head->next->prev = node;   /* old first node points back to us */
    cache->head->next = node;         /* head points forward to us */
}

/* Remove a node from list and table, then free its memory. */
static void remove_node(LRUCache *cache, LRUNode *node)
{
    list_remove(node);
    ht_remove(cache->table, node->key);
    free(node->value);
    free(node);
    cache->size--;
}

LRUCache *lru_create(int capacity)
{
    LRUCache *cache = calloc(1, sizeof(LRUCache));
    if (cache == NULL)
        return NULL;

    cache->capacity = capacity;
    cache->head = calloc(1, sizeof(LRUNode));
    cache->tail = calloc(1, sizeof(LRUNode));
    cache->table = ht_create(capacity * 2);   /* 2x buckets keeps chains short */

    if (cache->head == NULL || cache->tail == NULL || cache->table == NULL) {
        free(cache->head);
        free(cache->tail);
        ht_free(cache->table);
        free(cache);
        return NULL;
    }
    cache->head->next = cache->tail;          /* empty list: head <-> tail */
    cache->tail->prev = cache->head;
    return cache;
}

int lru_get(LRUCache *cache, const char *key, double now, const char **value_out)
{
    LRUNode *node = ht_get(cache->table, key);
    if (node == NULL) {
        trace_add(cache->trace, "MISS: '%s' not found in the hash table", key);
        return RESULT_MISS;
    }
    if (is_expired(node->expire_at, now)) {
        trace_add(cache->trace, "EXPIRED: '%s' passed its TTL; node unlinked and freed", key);
        remove_node(cache, node);
        return RESULT_EXPIRED;
    }
    /* Hit: move the node to the front, it is now the most recently used. */
    list_remove(node);
    list_push_front(cache, node);
    trace_add(cache->trace, "HIT: '%s' found via hash table (bucket %d); node moved to MRU end",
              key, ht_bucket(cache->table, key));
    *value_out = node->value;
    return RESULT_HIT;
}

/* Returns 1 if an entry was evicted, 0 if not, -1 on allocation failure. */
int lru_put(LRUCache *cache, const char *key, const char *value, double expire_at)
{
    char *value_copy = copy_string(value);
    if (value_copy == NULL)
        return -1;

    LRUNode *node = ht_get(cache->table, key);
    if (node != NULL) {                     /* key exists: update value, count as a use */
        free(node->value);
        node->value = value_copy;
        node->expire_at = expire_at;
        list_remove(node);
        list_push_front(cache, node);
        trace_add(cache->trace, "UPDATE: '%s' value replaced; node moved to MRU end", key);
        return 0;
    }

    int evicted = 0;
    if (cache->size == cache->capacity) {   /* full: evict least recently used */
        LRUNode *victim = cache->tail->prev;
        trace_add(cache->trace, "EVICT: cache full, removed LRU node '%s' (just before tail)",
                  victim->key);
        remove_node(cache, victim);
        evicted = 1;
    }

    node = calloc(1, sizeof(LRUNode));
    if (node == NULL || !ht_put(cache->table, key, node)) {
        free(node);
        free(value_copy);
        return -1;
    }
    copy_key(node->key, key);
    node->value = value_copy;
    node->expire_at = expire_at;
    list_push_front(cache, node);
    cache->size++;
    trace_add(cache->trace, "INSERT: new node '%s' linked at MRU end, hash bucket %d",
              key, ht_bucket(cache->table, key));
    return evicted;
}

int lru_delete(LRUCache *cache, const char *key)
{
    LRUNode *node = ht_get(cache->table, key);
    if (node == NULL)
        return 0;
    remove_node(cache, node);
    trace_add(cache->trace, "DELETE: '%s' unlinked and freed", key);
    return 1;
}

/* Free every real node; leave an empty list head <-> tail. */
void lru_clear(LRUCache *cache)
{
    LRUNode *node = cache->head->next;
    while (node != cache->tail) {
        LRUNode *next = node->next;   /* remember next before freeing */
        free(node->value);
        free(node);
        node = next;
    }
    cache->head->next = cache->tail;
    cache->tail->prev = cache->head;
    ht_clear(cache->table);
    cache->size = 0;
}

void lru_free(LRUCache *cache)
{
    if (cache == NULL)
        return;
    lru_clear(cache);
    free(cache->head);
    free(cache->tail);
    ht_free(cache->table);
    free(cache);
}

/* Fill `out` in list order, MRU first. Returns the number of entries. */
int lru_snapshot(LRUCache *cache, EntryInfo *out, int max)
{
    int count = 0;
    for (LRUNode *node = cache->head->next; node != cache->tail && count < max; node = node->next) {
        EntryInfo *info = &out[count];
        memset(info, 0, sizeof(EntryInfo));
        copy_key(info->key, node->key);
        info->value = node->value;
        info->expire_at = node->expire_at;
        info->slot = count;
        info->bucket = ht_bucket(cache->table, node->key);
        info->in_use = 1;
        count++;
    }
    if (count > 0 && cache->size == cache->capacity)
        out[count - 1].next_victim = 1;     /* the node before tail goes first */
    return count;
}

/* Structure bytes: nodes (+2 dummies) + hash table. Value strings are excluded. */
long long lru_memory_bytes(LRUCache *cache)
{
    return (long long)sizeof(LRUCache)
         + (long long)(cache->size + 2) * sizeof(LRUNode)
         + ht_memory_bytes(cache->table);
}
