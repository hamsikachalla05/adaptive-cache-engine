/*
 * cache.h - PUBLIC interface of the caching library.
 *
 * One Cache object wraps exactly one replacement policy (LRU, LFU or Second
 * Chance) and adds: TTL expiration, hit/miss/eviction statistics, operation
 * tracing and (optionally) adaptive policy selection.
 */
#ifndef CACHE_H
#define CACHE_H

#include "common.h"
#include "lru.h"
#include "lfu.h"
#include "second_chance.h"

#define POLICY_LRU            0
#define POLICY_LFU            1
#define POLICY_SECOND_CHANCE  2
#define POLICY_ADAPTIVE       3   /* only valid for cache_create() */
#define NUM_POLICIES          3
#define MAX_HISTORY           64  /* policy switches remembered */

typedef struct {
    long long request_number;          /* request at which the switch happened */
    int       from_policy;
    int       to_policy;
    double    hit_rates[NUM_POLICIES]; /* replay hit rates that caused the switch */
    long long hits_before;             /* live hits before this request (for timelines) */
} SwitchRecord;

typedef struct {
    long long hits, misses, evictions, expirations;
    int       size, capacity;
    int       policy;                  /* active policy (POLICY_LRU/LFU/SECOND_CHANCE) */
    int       adaptive;                /* 1 if adaptive mode is on */
    int       hand;                    /* clock hand (Second Chance only) */
    int       switches, evaluations;
    double    eval_seconds;            /* total time spent evaluating + migrating */
    long long memory_bytes;            /* ESTIMATED structure bytes (values excluded) */
    double    last_rates[NUM_POLICIES];/* hit rates from the latest evaluation */
    int       dynamic;                 /* 1 = dynamic evaluation interval */
    int       current_interval;        /* requests until the next scheduled evaluation */
    int       early_evaluations;       /* evaluations triggered by a hit-rate drop */
    int       lfu_aging_interval;      /* 0 = standard LFU */
    int       agings;                  /* LFU aging passes so far (active LFU only) */
} CacheStats;

typedef struct {
    int    policy;          /* active policy */
    void  *instance;        /* LRUCache*, LFUCache* or SecondChanceCache* */
    int    capacity;
    double ttl_seconds;     /* 0 = TTL disabled */
    double manual_time;     /* <0: use the real clock, >=0: fake time (tests/demos) */
    long long hits, misses, evictions, expirations;
    int    tracing;
    char   trace[TRACE_LEN];
    int    lfu_aging_interval; /* passed to every LFU structure this cache creates */

    /* adaptive mode */
    int    adaptive;
    int    start_policy;    /* policy restored by cache_reset() */
    char  *window;          /* ring buffer of the last window_size keys,
                               key i is at window + i * MAX_KEY_LEN */
    int    window_size, window_count, window_next;
    int    eval_interval;   /* base interval: evaluate after this many requests */
    double threshold;       /* switch only if better by more than this (percentage points) */
    int    since_eval;
    int    switches, evaluations;
    double eval_seconds;
    double last_rates[NUM_POLICIES];
    char   reason[320];

    /* dynamic evaluation (optional, off = original fixed-interval mode) */
    int    dynamic;
    int    current_interval;   /* grows while stable, back to eval_interval on change */
    int    period_hits;        /* live hits since the last evaluation */
    int    period_requests;    /* live requests since the last evaluation */
    double reference_rate;     /* live hit rate of the previous period, -1 = unknown */
    int    early_evaluations;
    SwitchRecord history[MAX_HISTORY];
    int    history_count;
} Cache;

/* ---- public API ---- */
Cache      *cache_create(int policy, int capacity, double ttl_seconds);
void        cache_free(Cache *cache);
int         cache_get(Cache *cache, const char *key, char *value_out, int out_size);
int         cache_put(Cache *cache, const char *key, const char *value);
int         cache_delete(Cache *cache, const char *key);
int         cache_access(Cache *cache, const char *key);   /* get, and put on a miss */
void        cache_reset(Cache *cache);
void        cache_get_stats(Cache *cache, CacheStats *out);
int         cache_snapshot(Cache *cache, EntryInfo *out, int max);
const char *cache_last_trace(Cache *cache);
void        cache_set_tracing(Cache *cache, int on);
void        cache_set_ttl(Cache *cache, double ttl_seconds);
void        cache_set_manual_time(Cache *cache, double now);
double      cache_run_sequence(Cache *cache, const char *keys_text);
const char *cache_policy_name(int policy);
void        cache_set_lfu_aging(Cache *cache, int aging_interval);   /* 0 = standard LFU */

/* ---- adaptive engine (adaptive.c) ---- */
int         cache_configure_adaptive(Cache *cache, int window_size, int eval_interval, double threshold);
void        cache_set_adaptive_dynamic(Cache *cache, int on);       /* 0 = fixed interval */
void        adaptive_record_result(Cache *cache, int hit);
const char *cache_adaptive_reason(Cache *cache);
int         cache_switch_history(Cache *cache, SwitchRecord *out, int max);
int         cache_migrate(Cache *cache, int new_policy);

/* ---- internal helpers shared between cache.c and adaptive.c ---- */
void        adaptive_record_request(Cache *cache, const char *key);
void       *policy_create(Cache *cache, int policy);
void        policy_free(int policy, void *instance);
int         policy_put(Cache *cache, const char *key, const char *value, double expire_at);
double      cache_now(Cache *cache);

#endif
