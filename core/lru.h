/*
 * lru.h - Least Recently Used cache: hash table + doubly linked list.
 */
#ifndef LRU_H
#define LRU_H

#include "hashtable.h"

typedef struct LRUNode {
    char   key[MAX_KEY_LEN];
    char  *value;              /* malloc'd copy of the value */
    double expire_at;          /* 0 = no TTL */
    struct LRUNode *prev;      /* towards the head (more recently used) */
    struct LRUNode *next;      /* towards the tail (less recently used) */
} LRUNode;

typedef struct {
    int capacity;
    int size;
    LRUNode *head;             /* dummy node: head->next is the MOST recently used  */
    LRUNode *tail;             /* dummy node: tail->prev is the LEAST recently used */
    HashTable *table;          /* key -> LRUNode* */
    char *trace;               /* explanation buffer, or NULL when tracing is off */
} LRUCache;

LRUCache *lru_create(int capacity);
int       lru_get(LRUCache *cache, const char *key, double now, const char **value_out);
int       lru_put(LRUCache *cache, const char *key, const char *value, double expire_at);
int       lru_delete(LRUCache *cache, const char *key);
void      lru_clear(LRUCache *cache);
void      lru_free(LRUCache *cache);
int       lru_snapshot(LRUCache *cache, EntryInfo *out, int max);
long long lru_memory_bytes(LRUCache *cache);

#endif
