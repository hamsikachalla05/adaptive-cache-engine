/*
 * hashtable.h - string -> pointer hash table with separate chaining.
 * Every policy uses one to find its node/slot for a key in O(1) average time.
 */
#ifndef HASHTABLE_H
#define HASHTABLE_H

#include "common.h"

typedef struct HashNode {
    char key[MAX_KEY_LEN];
    void *item;              /* the policy's own node (LRUNode*, LFUEntry*, SCSlot*) */
    struct HashNode *next;   /* next node in the same bucket (collision chain) */
} HashNode;

typedef struct {
    HashNode **buckets;      /* array of chain heads, one per bucket */
    int num_buckets;
    int count;               /* number of keys stored */
} HashTable;

unsigned long hash_string(const char *key);
int        ht_bucket(HashTable *table, const char *key);
HashTable *ht_create(int num_buckets);
void      *ht_get(HashTable *table, const char *key);
int        ht_put(HashTable *table, const char *key, void *item);
int        ht_remove(HashTable *table, const char *key);
void       ht_clear(HashTable *table);
void       ht_free(HashTable *table);
long long  ht_memory_bytes(HashTable *table);

#endif
