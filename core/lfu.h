/*
 * lfu.h - Least Frequently Used cache: hash table + array of entries with
 *         frequency counters and a "last used" timestamp for tie-breaking.
 */
#ifndef LFU_H
#define LFU_H

#include "hashtable.h"

typedef struct {
    char      key[MAX_KEY_LEN];
    char     *value;           /* malloc'd copy of the value */
    double    expire_at;       /* 0 = no TTL */
    long long frequency;       /* how many times this key has been used */
    long long last_used;       /* logical time of the most recent use */
    int       in_use;          /* 0 = empty slot */
} LFUEntry;

typedef struct {
    int capacity;
    int size;
    LFUEntry *entries;         /* fixed array of `capacity` slots */
    long long tick;            /* logical clock, +1 on every access */
    int aging_interval;        /* 0 = standard LFU; N = halve all frequencies every N lookups */
    int lookups_since_aging;
    int agings;                /* how many times aging has run */
    HashTable *table;          /* key -> LFUEntry* */
    char *trace;
} LFUCache;

LFUCache *lfu_create(int capacity);
int       lfu_get(LFUCache *cache, const char *key, double now, const char **value_out);
int       lfu_put(LFUCache *cache, const char *key, const char *value, double expire_at);
int       lfu_delete(LFUCache *cache, const char *key);
void      lfu_clear(LFUCache *cache);
void      lfu_free(LFUCache *cache);
int       lfu_snapshot(LFUCache *cache, EntryInfo *out, int max);
long long lfu_memory_bytes(LFUCache *cache);

#endif
