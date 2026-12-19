/*
 * test_cache.c - standalone tests for the C library (no Python needed).
 * Every test uses a tiny request sequence whose result can be traced by hand.
 *
 * Build & run:  see build.bat / build.sh  ->  build/test_cache
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cache.h"

static int checks_run = 0, checks_failed = 0;

#define CHECK(condition, message) do {                                   \
        checks_run++;                                                    \
        if (!(condition)) {                                              \
            checks_failed++;                                             \
            printf("    FAIL line %d: %s\n", __LINE__, message);         \
        }                                                                \
    } while (0)

static const int POLICIES[] = {POLICY_LRU, POLICY_LFU, POLICY_SECOND_CHANCE};

/* Find an entry in the cache's snapshot; returns 1 and fills *out if present. */
static int find_entry(Cache *cache, const char *key, EntryInfo *out)
{
    EntryInfo entries[64];
    int n = cache_snapshot(cache, entries, 64);
    for (int i = 0; i < n; i++) {
        if (entries[i].in_use && strcmp(entries[i].key, key) == 0) {
            *out = entries[i];
            return 1;
        }
    }
    return 0;
}

static int contains(Cache *cache, const char *key)
{
    EntryInfo info;
    return find_entry(cache, key, &info);
}

static CacheStats stats_of(Cache *cache)
{
    CacheStats stats;
    cache_get_stats(cache, &stats);
    return stats;
}

/* ------------------------------------------------------------------ */

static void test_hash_collisions(void)
{
    printf("  hash table collisions (1 bucket = every key collides)\n");
    HashTable *table = ht_create(1);
    int a = 1, b = 2, c = 3;
    ht_put(table, "a", &a);
    ht_put(table, "b", &b);
    ht_put(table, "c", &c);                 /* chain is now c -> b -> a */
    CHECK(table->count == 3, "3 keys stored in one bucket");
    CHECK(ht_get(table, "a") == &a && ht_get(table, "b") == &b && ht_get(table, "c") == &c,
          "every key found by walking the chain");
    CHECK(ht_remove(table, "b") == 1, "remove from middle of chain");
    CHECK(ht_get(table, "a") == &a && ht_get(table, "c") == &c, "neighbours still reachable");
    CHECK(ht_get(table, "b") == NULL, "removed key gone");
    CHECK(ht_remove(table, "c") == 1 && ht_remove(table, "a") == 1, "remove head and tail");
    CHECK(table->count == 0 && table->buckets[0] == NULL, "chain empty");
    CHECK(ht_remove(table, "zzz") == 0, "removing a missing key returns 0");
    ht_put(table, "a", &a);
    ht_put(table, "a", &b);                 /* same key -> overwrite, not a duplicate */
    CHECK(table->count == 1 && ht_get(table, "a") == &b, "put on existing key overwrites");
    ht_free(table);
}

static void test_empty_cache(void)
{
    printf("  empty cache\n");
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 3, 0);
        CHECK(cache_get(cache, "A", NULL, 0) == RESULT_MISS, "get on empty cache is a miss");
        CacheStats s = stats_of(cache);
        CHECK(s.size == 0 && s.misses == 1 && s.hits == 0, "stats after one miss");
        CHECK(cache_delete(cache, "A") == 0, "delete on empty cache returns 0");
        cache_free(cache);
    }
}

static void test_capacity_one(void)
{
    printf("  capacity of one\n");
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 1, 0);
        cache_access(cache, "A");
        cache_access(cache, "B");           /* must evict A */
        CacheStats s = stats_of(cache);
        CHECK(s.size == 1 && s.evictions == 1, "one entry, one eviction");
        CHECK(contains(cache, "B") && !contains(cache, "A"), "B replaced A");
        CHECK(cache_access(cache, "B") == 1, "B is a hit");
        cache_free(cache);
    }
}

static void test_repeated_requests(void)
{
    printf("  repeated requests\n");
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 3, 0);
        for (int r = 0; r < 5; r++)
            cache_access(cache, "A");
        CacheStats s = stats_of(cache);
        CHECK(s.misses == 1 && s.hits == 4 && s.size == 1, "A x5 -> 1 miss, 4 hits");
        cache_free(cache);
    }
}

static void test_overflow_and_duplicates(void)
{
    printf("  overflow and duplicate keys\n");
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 3, 0);
        const char *keys[] = {"A", "B", "C", "D", "E"};
        for (int k = 0; k < 5; k++)
            cache_access(cache, keys[k]);
        CacheStats s = stats_of(cache);
        CHECK(s.size == 3 && s.evictions == 2, "5 keys into capacity 3 -> 2 evictions");
        cache_free(cache);

        cache = cache_create(POLICIES[i], 3, 0);
        char value[32];
        cache_put(cache, "A", "first");
        CHECK(cache_put(cache, "A", "second") == 0, "updating a key evicts nothing");
        CHECK(stats_of(cache).size == 1, "duplicate key stored once");
        cache_get(cache, "A", value, sizeof(value));
        CHECK(strcmp(value, "second") == 0, "latest value returned");
        cache_free(cache);
    }
}

static void test_lru_movement(void)
{
    printf("  LRU node movement\n");
    Cache *cache = cache_create(POLICY_LRU, 3, 0);
    cache_access(cache, "A");
    cache_access(cache, "B");
    cache_access(cache, "C");                /* list (MRU first): C B A */
    EntryInfo e[3];
    cache_snapshot(cache, e, 3);
    CHECK(!strcmp(e[0].key, "C") && !strcmp(e[1].key, "B") && !strcmp(e[2].key, "A"), "order C B A");

    cache_access(cache, "A");                /* hit moves A to front: A C B */
    cache_snapshot(cache, e, 3);
    CHECK(!strcmp(e[0].key, "A") && !strcmp(e[1].key, "C") && !strcmp(e[2].key, "B"), "order A C B");

    cache_access(cache, "D");                /* evicts LRU = B: D A C */
    cache_snapshot(cache, e, 3);
    CHECK(!strcmp(e[0].key, "D") && !strcmp(e[1].key, "A") && !strcmp(e[2].key, "C"), "order D A C");
    CHECK(!contains(cache, "B"), "B (least recently used) evicted");

    /* the prev pointers must mirror the next pointers */
    LRUCache *lru = cache->instance;
    CHECK(lru->tail->prev == lru->head->next->next->next, "backward links consistent");
    cache_free(cache);
}

static void test_lfu_frequency_and_ties(void)
{
    printf("  LFU frequency increments and ties\n");
    Cache *cache = cache_create(POLICY_LFU, 3, 0);
    cache_access(cache, "A");
    cache_access(cache, "A");
    cache_access(cache, "A");                /* A: frequency 3 */
    EntryInfo info;
    find_entry(cache, "A", &info);
    CHECK(info.frequency == 3, "A frequency is 3 after 3 accesses");

    cache_access(cache, "B");                /* B: f=1, older */
    cache_access(cache, "C");                /* C: f=1, newer */
    cache_access(cache, "D");                /* tie B/C at f=1 -> evict older B */
    CHECK(!contains(cache, "B"), "tie broken by least recent use (B evicted)");
    CHECK(contains(cache, "A") && contains(cache, "C") && contains(cache, "D"), "A, C, D remain");
    cache_free(cache);

    cache = cache_create(POLICY_LFU, 2, 0);
    cache_access(cache, "X");
    cache_access(cache, "Y");
    cache_access(cache, "Y");                /* Y: f=2 */
    cache_access(cache, "Z");                /* X has lowest frequency -> evicted */
    CHECK(!contains(cache, "X") && contains(cache, "Y"), "lowest frequency evicted");
    cache_free(cache);
}

static void test_lfu_aging(void)
{
    printf("  LFU frequency aging\n");
    /* Same requests: A A A B C D (capacity 3).
       Standard LFU: A has f=3, tie B/C at f=1 -> B evicted.
       Aging every 4 lookups: before lookup 4 (B), A's 3 is halved to 1, so
       A, B, C all have f=1 and A (oldest use) is evicted instead. */
    const char *keys[] = {"A", "A", "A", "B", "C", "D"};

    Cache *standard = cache_create(POLICY_LFU, 3, 0);
    for (int i = 0; i < 6; i++)
        cache_access(standard, keys[i]);
    CHECK(contains(standard, "A") && !contains(standard, "B"), "standard LFU keeps old-popular A");
    CHECK(stats_of(standard).agings == 0, "standard LFU never ages");
    cache_free(standard);

    Cache *aged = cache_create(POLICY_LFU, 3, 0);
    cache_set_lfu_aging(aged, 4);
    for (int i = 0; i < 6; i++)
        cache_access(aged, keys[i]);
    CacheStats s = stats_of(aged);
    CHECK(s.agings == 1 && s.lfu_aging_interval == 4, "aging ran once after 4 lookups");
    CHECK(!contains(aged, "A") && contains(aged, "B"), "aged LFU evicts the stale key A");
    EntryInfo info;
    find_entry(aged, "B", &info);
    CHECK(info.frequency == 1, "frequency never drops below 1");

    cache_reset(aged);                       /* setting survives a reset */
    CHECK(stats_of(aged).lfu_aging_interval == 4 && ((LFUCache *)aged->instance)->aging_interval == 4,
          "aging setting kept after reset");
    cache_free(aged);
}

static void test_dynamic_adaptive(void)
{
    printf("  dynamic adaptive evaluation interval\n");
    /* Stable workload: the same key 200 times, base interval 10. */
    Cache *fixed = cache_create(POLICY_ADAPTIVE, 2, 0);
    cache_configure_adaptive(fixed, 10, 10, 5.0);
    Cache *dynamic = cache_create(POLICY_ADAPTIVE, 2, 0);
    cache_configure_adaptive(dynamic, 10, 10, 5.0);
    cache_set_adaptive_dynamic(dynamic, 1);
    for (int i = 0; i < 200; i++) {
        cache_access(fixed, "SAME");
        cache_access(dynamic, "SAME");
    }
    /* dynamic gaps: 10, 20, 40, 80 (capped at 8x) -> evaluations at 10, 30, 70, 150 */
    CHECK(stats_of(fixed).evaluations == 20, "fixed mode evaluates every 10 requests");
    CHECK(stats_of(dynamic).evaluations == 4, "dynamic mode backs off while stable");
    CHECK(stats_of(dynamic).current_interval == 80, "interval capped at 8x the base");
    CHECK(stats_of(fixed).hits == stats_of(dynamic).hits, "same hits on a stable workload");
    cache_free(fixed);

    /* Hit rate collapse: 100% hits, then unique keys -> early evaluation. */
    char key[16];
    for (int i = 0; i < 20; i++) {
        sprintf(key, "U%d", i);
        cache_access(dynamic, key);
    }
    CacheStats s = stats_of(dynamic);
    CHECK(s.early_evaluations >= 1, "hit-rate drop triggers an early evaluation");
    CHECK(s.current_interval < 80, "interval shrank again after the drop");
    printf("    reason: %s\n", cache_adaptive_reason(dynamic));
    cache_free(dynamic);
}

static void test_second_chance(void)
{
    printf("  Second Chance reference bits, wraparound, all bits set\n");
    Cache *cache = cache_create(POLICY_SECOND_CHANCE, 3, 0);
    cache_access(cache, "A");                /* slot 0, ref 1 */
    cache_access(cache, "B");                /* slot 1, ref 1 */
    cache_access(cache, "C");                /* slot 2, ref 1, hand still 0 */
    EntryInfo s[3];
    cache_snapshot(cache, s, 3);
    CHECK(s[0].ref_bit == 1 && s[1].ref_bit == 1 && s[2].ref_bit == 1, "new entries start with ref 1");
    CHECK(stats_of(cache).hand == 0, "hand not moved while empty slots exist");

    /* All bits are 1: the hand clears 0,1,2, wraps to 0 and evicts A there. */
    cache_access(cache, "D");
    cache_snapshot(cache, s, 3);
    CHECK(!strcmp(s[0].key, "D") && s[0].ref_bit == 1, "D replaced A in slot 0");
    CHECK(s[1].ref_bit == 0 && s[2].ref_bit == 0, "B and C lost their reference bits");
    CHECK(stats_of(cache).hand == 1, "hand wrapped around and stopped after slot 0");

    cache_access(cache, "B");                /* hit: B's ref bit 0 -> 1 */
    cache_snapshot(cache, s, 3);
    CHECK(s[1].ref_bit == 1, "hit sets reference bit to 1");

    /* hand=1: B has ref 1 -> cleared (second chance); C has ref 0 -> evicted */
    cache_access(cache, "E");
    cache_snapshot(cache, s, 3);
    CHECK(!strcmp(s[2].key, "E") && contains(cache, "B") && !contains(cache, "C"),
          "B survived with a second chance, C evicted");
    CHECK(s[1].ref_bit == 0, "B's bit cleared during the sweep");
    CHECK(stats_of(cache).hand == 0, "hand moved from last slot back to slot 0");
    cache_free(cache);
}

static void test_next_victim_prediction(void)
{
    printf("  next_victim flag predicts the real eviction\n");
    srand(7);
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 4, 0);
        cache_set_lfu_aging(cache, i == 1 ? 9 : 0);   /* include aging for LFU */
        int predictions = 0, correct = 0;
        char key[16];
        for (int r = 0; r < 3000; r++) {
            sprintf(key, "k%d", rand() % 9);
            EntryInfo entries[4], info;
            char predicted[MAX_KEY_LEN] = "";
            int n = cache_snapshot(cache, entries, 4);
            for (int e = 0; e < n; e++)
                if (entries[e].next_victim)
                    copy_key(predicted, entries[e].key);
            int will_evict = stats_of(cache).size == 4 && !find_entry(cache, key, &info);
            /* aging can run during this lookup and change LFU's choice; skip those */
            int aging_now = i == 1 && ((LFUCache *)cache->instance)->lookups_since_aging == 8;
            cache_access(cache, key);
            if (will_evict && !aging_now) {
                predictions++;
                correct += predicted[0] != '\0' && !contains(cache, predicted);
            }
        }
        CHECK(predictions > 100 && predictions == correct, "every predicted victim was the one evicted");
        cache_free(cache);
    }
}

static void test_ttl(void)
{
    printf("  TTL expiration\n");
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 3, 10.0);   /* TTL = 10 s */
        cache_set_manual_time(cache, 100.0);
        cache_put(cache, "A", "alpha");
        cache_set_manual_time(cache, 105.0);
        CHECK(cache_get(cache, "A", NULL, 0) == RESULT_HIT, "hit before TTL");
        cache_set_manual_time(cache, 110.0);
        CHECK(cache_get(cache, "A", NULL, 0) == RESULT_EXPIRED, "expired at TTL");
        CacheStats s = stats_of(cache);
        CHECK(s.expirations == 1 && s.misses == 1 && s.evictions == 0 && s.size == 0,
              "expiration counted separately and entry removed");
        cache_free(cache);
    }
    Cache *cache = cache_create(POLICY_LRU, 3, 0);            /* TTL disabled */
    cache_set_manual_time(cache, 0);
    cache_put(cache, "A", "alpha");
    cache_set_manual_time(cache, 1e9);
    CHECK(cache_get(cache, "A", NULL, 0) == RESULT_HIT, "no TTL -> never expires");
    cache_free(cache);
}

static void test_adaptive_switch(void)
{
    printf("  adaptive policy switching\n");
    /* Pattern "H H X1 X2 H X3 X4 H ...": H is hot, X keys are a one-time scan.
       Capacity 2: LRU/Second Chance keep losing H, LFU keeps it (higher frequency). */
    Cache *cache = cache_create(POLICY_ADAPTIVE, 2, 0);
    CHECK(cache_configure_adaptive(cache, 30, 30, 5.0) == 1, "configure adaptive");
    CHECK(cache->policy == POLICY_LRU, "adaptive starts with LRU");
    cache_access(cache, "H");
    cache_access(cache, "H");
    char key[16];
    for (int i = 1; i <= 10; i++) {
        sprintf(key, "X%d", 2 * i - 1);
        cache_access(cache, key);
        sprintf(key, "X%d", 2 * i);
        cache_access(cache, key);
        cache_access(cache, "H");
    }
    CacheStats s = stats_of(cache);
    CHECK(s.evaluations == 1, "evaluated once after 30 requests");
    CHECK(s.policy == POLICY_LFU && s.switches == 1, "switched LRU -> LFU");
    CHECK(s.last_rates[POLICY_LFU] - s.last_rates[POLICY_LRU] > 5.0, "LFU better by more than threshold");
    SwitchRecord history[4];
    CHECK(cache_switch_history(cache, history, 4) == 1 && history[0].from_policy == POLICY_LRU
          && history[0].to_policy == POLICY_LFU, "switch recorded in history");
    printf("    replay hit rates: LRU %.1f%%  LFU %.1f%%  SC %.1f%%\n",
           s.last_rates[0], s.last_rates[1], s.last_rates[2]);
    printf("    reason: %s\n", cache_adaptive_reason(cache));
    cache_free(cache);

    /* Uniform-ish pattern where all policies tie: must NOT switch. */
    cache = cache_create(POLICY_ADAPTIVE, 2, 0);
    cache_configure_adaptive(cache, 20, 20, 5.0);
    for (int i = 0; i < 40; i++)
        cache_access(cache, "SAME");
    s = stats_of(cache);
    CHECK(s.evaluations == 2 && s.switches == 0 && s.policy == POLICY_LRU, "equal results keep current policy");
    cache_free(cache);
}

static void test_migration(void)
{
    printf("  cache-state migration\n");
    Cache *cache = cache_create(POLICY_LRU, 3, 50.0);
    cache_set_manual_time(cache, 100.0);
    cache_put(cache, "A", "va");
    cache_put(cache, "B", "vb");
    cache_put(cache, "C", "vc");
    cache_get(cache, "A", NULL, 0);           /* LRU order now A C B (B least recent) */

    CHECK(cache_migrate(cache, POLICY_LFU) == 1, "migrate LRU -> LFU");
    CHECK(cache->policy == POLICY_LFU && stats_of(cache).size == 3, "all 3 entries moved");
    EntryInfo info;
    find_entry(cache, "C", &info);
    CHECK(info.expire_at == 150.0 && info.frequency == 1, "expiry kept, frequency reset to 1");
    char value[16];
    cache_get(cache, "C", value, sizeof(value));
    CHECK(strcmp(value, "vc") == 0, "value preserved");

    cache_put(cache, "D", "vd");              /* B was least valuable -> evicted first */
    CHECK(!contains(cache, "B") && contains(cache, "A"), "migration kept LRU's eviction order");

    CHECK(cache_migrate(cache, POLICY_SECOND_CHANCE) == 1, "migrate LFU -> Second Chance");
    EntryInfo slots[3];
    cache_snapshot(cache, slots, 3);
    CHECK(slots[0].ref_bit && slots[1].ref_bit && slots[2].ref_bit, "all reference bits start at 1");

    cache_set_manual_time(cache, 151.0);      /* everything has expired now */
    cache_migrate(cache, POLICY_LRU);
    CacheStats s = stats_of(cache);
    CHECK(s.size == 0 && s.expirations == 3, "expired entries dropped during migration");
    cache_free(cache);
}

static void test_invalid_inputs(void)
{
    printf("  invalid inputs\n");
    CHECK(cache_create(POLICY_LRU, 0, 0) == NULL, "capacity 0 rejected");
    CHECK(cache_create(9, 3, 0) == NULL, "unknown policy rejected");
    CHECK(cache_create(POLICY_LRU, 3, -1) == NULL, "negative TTL rejected");
    Cache *cache = cache_create(POLICY_LRU, 3, 0);
    char long_key[100];
    memset(long_key, 'k', 99);
    long_key[99] = '\0';
    CHECK(cache_get(cache, NULL, NULL, 0) == -1, "NULL key");
    CHECK(cache_get(cache, "", NULL, 0) == -1, "empty key");
    CHECK(cache_get(cache, long_key, NULL, 0) == -1, "key too long");
    CHECK(cache_put(cache, "a b", "v") == -1, "key with space");
    CHECK(cache_put(cache, "A", NULL) == -1, "NULL value");
    CHECK(cache_get(NULL, "A", NULL, 0) == -1, "NULL cache");
    CHECK(cache_configure_adaptive(cache, 0, 10, 5) == 0, "window size 0 rejected");
    CHECK(cache_migrate(cache, 7) == 0, "unknown migration target rejected");
    CHECK(stats_of(cache).hits + stats_of(cache).misses == 0, "invalid calls not counted");
    cache_free(NULL);                         /* must not crash */
    cache_free(cache);
}

static void test_memory_and_consistency(void)
{
    printf("  memory allocation, cleanup and structural consistency\n");
    srand(42);
    for (int i = 0; i < 3; i++) {
        Cache *cache = cache_create(POLICIES[i], 16, 0);
        char key[16];
        for (int r = 0; r < 20000; r++) {     /* random gets, puts and deletes */
            sprintf(key, "k%d", rand() % 40);
            if (r % 7 == 0)
                cache_delete(cache, key);
            else
                cache_access(cache, key);
        }
        CacheStats s = stats_of(cache);
        HashTable *table = i == 0 ? ((LRUCache *)cache->instance)->table
                         : i == 1 ? ((LFUCache *)cache->instance)->table
                                  : ((SecondChanceCache *)cache->instance)->table;
        CHECK(table->count == s.size, "hash table count equals cache size");
        CHECK(s.size <= 16, "size never exceeds capacity");

        cache_reset(cache);
        s = stats_of(cache);
        CHECK(s.size == 0 && s.hits == 0 && s.misses == 0, "reset empties cache");
        cache_free(cache);
    }
    /* create/free many caches: would crash or exhaust memory if frees were wrong */
    for (int round = 0; round < 2000; round++) {
        Cache *cache = cache_create(round % 4, 8, 1.0);
        cache_run_sequence(cache, "a b c d e f g h i j a b c a");
        cache_free(cache);
    }
    CHECK(1, "2000 create/fill/free rounds completed");
}

int main(void)
{
    printf("Running cache engine tests\n");
    test_hash_collisions();
    test_empty_cache();
    test_capacity_one();
    test_repeated_requests();
    test_overflow_and_duplicates();
    test_lru_movement();
    test_lfu_frequency_and_ties();
    test_lfu_aging();
    test_second_chance();
    test_next_victim_prediction();
    test_ttl();
    test_adaptive_switch();
    test_dynamic_adaptive();
    test_migration();
    test_invalid_inputs();
    test_memory_and_consistency();
    printf("\n%d checks, %d failed\n", checks_run, checks_failed);
#ifdef MEMCHECK
    if (mc_report() != 0)            /* every cache was freed, so nothing may remain */
        return 1;
#endif
    return checks_failed == 0 ? 0 : 1;
}
