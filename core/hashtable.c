/*
 * hashtable.c - hash table with separate chaining.
 *
 *   buckets[0] -> NULL
 *   buckets[1] -> ["B"] -> ["Q"] -> NULL     <- "B" and "Q" collided
 *   buckets[2] -> ["A"] -> NULL
 *
 * A key is hashed to a bucket index; keys that land in the same bucket are kept
 * in a singly linked list. With num_buckets >= number of keys the chains stay
 * short, so get/put/remove are O(1) on average (O(n) worst case if every key
 * collides).
 */
#include <stdlib.h>
#include <string.h>
#include "hashtable.h"

/* djb2 string hash (Dan Bernstein): hash = hash * 33 + character. */
unsigned long hash_string(const char *key)
{
    unsigned long hash = 5381;
    while (*key != '\0') {
        hash = hash * 33 + (unsigned char)(*key);
        key++;
    }
    return hash;
}

/* Which bucket a key belongs to: hash modulo the number of buckets. */
int ht_bucket(HashTable *table, const char *key)
{
    return (int)(hash_string(key) % (unsigned long)table->num_buckets);
}

HashTable *ht_create(int num_buckets)
{
    if (num_buckets < 1)
        num_buckets = 1;

    HashTable *table = malloc(sizeof(HashTable));
    if (table == NULL)
        return NULL;

    /* calloc sets every bucket pointer to NULL (= empty chain) */
    table->buckets = calloc(num_buckets, sizeof(HashNode *));
    if (table->buckets == NULL) {
        free(table);
        return NULL;
    }
    table->num_buckets = num_buckets;
    table->count = 0;
    return table;
}

/* Walk the chain of the key's bucket; return the stored item or NULL. */
void *ht_get(HashTable *table, const char *key)
{
    HashNode *node = table->buckets[ht_bucket(table, key)];
    while (node != NULL) {
        if (strcmp(node->key, key) == 0)
            return node->item;
        node = node->next;
    }
    return NULL;
}

/* Insert key -> item, or overwrite the item if the key already exists.
 * Returns 1 on success, 0 if malloc failed. */
int ht_put(HashTable *table, const char *key, void *item)
{
    int bucket = ht_bucket(table, key);

    for (HashNode *node = table->buckets[bucket]; node != NULL; node = node->next) {
        if (strcmp(node->key, key) == 0) {
            node->item = item;
            return 1;
        }
    }

    HashNode *node = malloc(sizeof(HashNode));
    if (node == NULL)
        return 0;
    copy_key(node->key, key);
    node->item = item;
    node->next = table->buckets[bucket];   /* new node goes to the front of the chain */
    table->buckets[bucket] = node;
    table->count++;
    return 1;
}

/* Unlink and free the node for key. Returns 1 if removed, 0 if not found. */
int ht_remove(HashTable *table, const char *key)
{
    int bucket = ht_bucket(table, key);
    HashNode *prev = NULL;
    HashNode *node = table->buckets[bucket];

    while (node != NULL) {
        if (strcmp(node->key, key) == 0) {
            if (prev == NULL)
                table->buckets[bucket] = node->next;   /* removing the chain head */
            else
                prev->next = node->next;              /* bypass the removed node */
            free(node);
            table->count--;
            return 1;
        }
        prev = node;
        node = node->next;
    }
    return 0;
}

/* Free every chain node but keep the bucket array. */
void ht_clear(HashTable *table)
{
    for (int i = 0; i < table->num_buckets; i++) {
        HashNode *node = table->buckets[i];
        while (node != NULL) {
            HashNode *next = node->next;   /* save before freeing */
            free(node);
            node = next;
        }
        table->buckets[i] = NULL;
    }
    table->count = 0;
}

void ht_free(HashTable *table)
{
    if (table == NULL)
        return;
    ht_clear(table);
    free(table->buckets);
    free(table);
}

/* Estimated bytes used by the table structure (not by the values it points to). */
long long ht_memory_bytes(HashTable *table)
{
    return (long long)sizeof(HashTable)
         + (long long)table->num_buckets * sizeof(HashNode *)
         + (long long)table->count * sizeof(HashNode);
}
