/*
 * second_chance.h - Second Chance (Clock) cache: circular array of slots,
 *                   one reference bit per slot, a clock hand and a hash table.
 */
#ifndef SECOND_CHANCE_H
#define SECOND_CHANCE_H

#include "hashtable.h"

typedef struct {
    char   key[MAX_KEY_LEN];
    char  *value;              /* malloc'd copy of the value */
    double expire_at;          /* 0 = no TTL */
    int    ref_bit;            /* 1 = used recently, gets a second chance */
    int    in_use;             /* 0 = empty slot */
} SCSlot;

typedef struct {
    int capacity;
    int size;
    SCSlot *slots;             /* circular array: after the last slot comes slot 0 */
    int hand;                  /* clock pointer: next slot to inspect for eviction */
    HashTable *table;          /* key -> SCSlot* */
    char *trace;
} SecondChanceCache;

SecondChanceCache *sc_create(int capacity);
int       sc_get(SecondChanceCache *cache, const char *key, double now, const char **value_out);
int       sc_put(SecondChanceCache *cache, const char *key, const char *value, double expire_at);
int       sc_delete(SecondChanceCache *cache, const char *key);
void      sc_clear(SecondChanceCache *cache);
void      sc_free(SecondChanceCache *cache);
int       sc_snapshot(SecondChanceCache *cache, EntryInfo *out, int max);
long long sc_memory_bytes(SecondChanceCache *cache);

#endif
