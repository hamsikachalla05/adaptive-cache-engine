/*
 * cache.c - the public Cache object.
 *
 * Every public function validates its input, then forwards the call to the
 * active policy with a switch statement. This layer also owns everything the
 * three policies have in common:
 *   - statistics (hits, misses, evictions, expirations)
 *   - TTL: put() stores expire_at = now + ttl; get() treats expired as a miss
 *   - the trace buffer that explains each operation for the dashboard
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cache.h"

/* A key must be non-empty, shorter than MAX_KEY_LEN and contain no whitespace. */
static int valid_key(const char *key)
{
    if (key == NULL || key[0] == '\0' || strlen(key) >= MAX_KEY_LEN)
        return 0;
    for (const char *p = key; *p != '\0'; p++)
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
            return 0;
    return 1;
}

double cache_now(Cache *cache)
{
    return cache->manual_time >= 0 ? cache->manual_time : time_now();
}

/* Point the policy at our trace buffer, or at NULL when tracing is off. */
static void attach_trace(Cache *cache)
{
    char *trace = cache->tracing ? cache->trace : NULL;
    switch (cache->policy) {
    case POLICY_LRU: ((LRUCache *)cache->instance)->trace = trace; break;
    case POLICY_LFU: ((LFUCache *)cache->instance)->trace = trace; break;
    default:         ((SecondChanceCache *)cache->instance)->trace = trace; break;
    }
}

/* ---------- dispatch helpers: forward to the active policy ---------- */

void *policy_create(Cache *cache, int policy)
{
    void *instance = NULL;
    switch (policy) {
    case POLICY_LRU: instance = lru_create(cache->capacity); break;
    case POLICY_LFU:
        instance = lfu_create(cache->capacity);
        if (instance != NULL)
            ((LFUCache *)instance)->aging_interval = cache->lfu_aging_interval;
        break;
    default:         instance = sc_create(cache->capacity);  break;
    }
    if (instance != NULL) {
        cache->policy = policy;
        cache->instance = instance;
        attach_trace(cache);
    }
    return instance;
}

void policy_free(int policy, void *instance)
{
    switch (policy) {
    case POLICY_LRU: lru_free(instance); break;
    case POLICY_LFU: lfu_free(instance); break;
    default:         sc_free(instance);  break;
    }
}

static int policy_get(Cache *cache, const char *key, const char **value_out)
{
    double now = cache_now(cache);
    switch (cache->policy) {
    case POLICY_LRU: return lru_get(cache->instance, key, now, value_out);
    case POLICY_LFU: return lfu_get(cache->instance, key, now, value_out);
    default:         return sc_get(cache->instance, key, now, value_out);
    }
}

int policy_put(Cache *cache, const char *key, const char *value, double expire_at)
{
    switch (cache->policy) {
    case POLICY_LRU: return lru_put(cache->instance, key, value, expire_at);
    case POLICY_LFU: return lfu_put(cache->instance, key, value, expire_at);
    default:         return sc_put(cache->instance, key, value, expire_at);
    }
}

/* ---------- public API ---------- */

Cache *cache_create(int policy, int capacity, double ttl_seconds)
{
    if (policy < POLICY_LRU || policy > POLICY_ADAPTIVE || capacity < 1 || ttl_seconds < 0)
        return NULL;

    Cache *cache = calloc(1, sizeof(Cache));
    if (cache == NULL)
        return NULL;
    cache->capacity = capacity;
    cache->ttl_seconds = ttl_seconds;
    cache->manual_time = -1;

    if (policy == POLICY_ADAPTIVE) {        /* adaptive mode starts with LRU */
        cache->adaptive = 1;
        policy = POLICY_LRU;
        if (!cache_configure_adaptive(cache, 200, 200, 5.0)) {
            free(cache);
            return NULL;
        }
    }
    cache->start_policy = policy;
    if (policy_create(cache, policy) == NULL) {
        free(cache->window);
        free(cache);
        return NULL;
    }
    return cache;
}

void cache_free(Cache *cache)
{
    if (cache == NULL)
        return;
    policy_free(cache->policy, cache->instance);
    free(cache->window);
    free(cache);
}

/*
 * Look up a key. Returns RESULT_HIT / RESULT_MISS / RESULT_EXPIRED, or -1 for
 * invalid input. On a hit the value is copied into value_out (if given).
 */
int cache_get(Cache *cache, const char *key, char *value_out, int out_size)
{
    if (cache == NULL || !valid_key(key))
        return -1;
    if (cache->tracing)
        cache->trace[0] = '\0';
    if (cache->adaptive)
        adaptive_record_request(cache, key);   /* may evaluate and switch policy */

    const char *value = NULL;
    int result = policy_get(cache, key, &value);
    if (result == RESULT_HIT) {
        cache->hits++;
        if (value_out != NULL && out_size > 0) {
            strncpy(value_out, value, out_size - 1);
            value_out[out_size - 1] = '\0';
        }
    } else {
        cache->misses++;
        if (result == RESULT_EXPIRED)
            cache->expirations++;              /* tracked separately from evictions */
    }
    if (cache->adaptive)
        adaptive_record_result(cache, result == RESULT_HIT);   /* live hit rate */
    return result;
}

/* Store with the TTL applied and count evictions (shared by put and access). */
static int put_with_ttl(Cache *cache, const char *key, const char *value)
{
    double expire_at = cache->ttl_seconds > 0 ? cache_now(cache) + cache->ttl_seconds : 0;
    int result = policy_put(cache, key, value, expire_at);
    if (result == 1)
        cache->evictions++;
    return result;
}

/* Insert or update. Returns 1 if something was evicted, 0 if not, -1 on error. */
int cache_put(Cache *cache, const char *key, const char *value)
{
    if (cache == NULL || !valid_key(key) || value == NULL)
        return -1;
    if (cache->tracing)
        cache->trace[0] = '\0';
    return put_with_ttl(cache, key, value);
}

int cache_delete(Cache *cache, const char *key)
{
    if (cache == NULL || !valid_key(key))
        return -1;
    if (cache->tracing)
        cache->trace[0] = '\0';
    switch (cache->policy) {
    case POLICY_LRU: return lru_delete(cache->instance, key);
    case POLICY_LFU: return lfu_delete(cache->instance, key);
    default:         return sc_delete(cache->instance, key);
    }
}

/*
 * One "request" as used by the simulator and benchmarks: read the key, and on a
 * miss load it into the cache (like reading from a slower backing store).
 * Returns 1 for a hit, 0 for a miss, -1 for invalid input.
 */
int cache_access(Cache *cache, const char *key)
{
    int result = cache_get(cache, key, NULL, 0);
    if (result == -1)
        return -1;
    if (result == RESULT_HIT)
        return 1;

    char value[MAX_KEY_LEN + 16];
    snprintf(value, sizeof(value), "value-of-%s", key);
    put_with_ttl(cache, key, value);        /* keeps get's trace lines */
    return 0;
}

/* Empty the cache, zero the statistics and restore the starting policy. */
void cache_reset(Cache *cache)
{
    if (cache == NULL)
        return;
    policy_free(cache->policy, cache->instance);
    policy_create(cache, cache->start_policy);
    cache->hits = cache->misses = cache->evictions = cache->expirations = 0;
    cache->trace[0] = '\0';
    if (cache->adaptive)
        cache_configure_adaptive(cache, cache->window_size, cache->eval_interval, cache->threshold);
}

void cache_get_stats(Cache *cache, CacheStats *out)
{
    memset(out, 0, sizeof(CacheStats));
    if (cache == NULL)
        return;
    out->hits = cache->hits;
    out->misses = cache->misses;
    out->evictions = cache->evictions;
    out->expirations = cache->expirations;
    out->capacity = cache->capacity;
    out->policy = cache->policy;
    out->adaptive = cache->adaptive;
    out->switches = cache->switches;
    out->evaluations = cache->evaluations;
    out->eval_seconds = cache->eval_seconds;
    memcpy(out->last_rates, cache->last_rates, sizeof(out->last_rates));
    out->dynamic = cache->dynamic;
    out->current_interval = cache->current_interval;
    out->early_evaluations = cache->early_evaluations;
    out->lfu_aging_interval = cache->lfu_aging_interval;

    switch (cache->policy) {
    case POLICY_LRU:
        out->size = ((LRUCache *)cache->instance)->size;
        out->memory_bytes = lru_memory_bytes(cache->instance);
        break;
    case POLICY_LFU:
        out->size = ((LFUCache *)cache->instance)->size;
        out->agings = ((LFUCache *)cache->instance)->agings;
        out->memory_bytes = lfu_memory_bytes(cache->instance);
        break;
    default:
        out->size = ((SecondChanceCache *)cache->instance)->size;
        out->hand = ((SecondChanceCache *)cache->instance)->hand;
        out->memory_bytes = sc_memory_bytes(cache->instance);
        break;
    }
    out->memory_bytes += sizeof(Cache);
    if (cache->adaptive)                    /* the request window is extra overhead */
        out->memory_bytes += (long long)cache->window_size * MAX_KEY_LEN;
}

/* Copy the current structure into `out` (see EntryInfo). Returns the count. */
int cache_snapshot(Cache *cache, EntryInfo *out, int max)
{
    if (cache == NULL || out == NULL)
        return 0;
    switch (cache->policy) {
    case POLICY_LRU: return lru_snapshot(cache->instance, out, max);
    case POLICY_LFU: return lfu_snapshot(cache->instance, out, max);
    default:         return sc_snapshot(cache->instance, out, max);
    }
}

const char *cache_last_trace(Cache *cache)
{
    return cache == NULL ? "" : cache->trace;
}

void cache_set_tracing(Cache *cache, int on)
{
    if (cache == NULL)
        return;
    cache->tracing = on ? 1 : 0;
    cache->trace[0] = '\0';
    attach_trace(cache);
}

/* New TTL applies to entries stored from now on; 0 disables TTL. */
void cache_set_ttl(Cache *cache, double ttl_seconds)
{
    if (cache != NULL && ttl_seconds >= 0)
        cache->ttl_seconds = ttl_seconds;
}

/* Turn optional LFU aging on (N = halve frequencies every N lookups) or off (0).
 * Stored in the Cache so LFU structures created later (reset, migration,
 * adaptive replays) use the same setting. */
void cache_set_lfu_aging(Cache *cache, int aging_interval)
{
    if (cache == NULL || aging_interval < 0)
        return;
    cache->lfu_aging_interval = aging_interval;
    if (cache->policy == POLICY_LFU)
        ((LFUCache *)cache->instance)->aging_interval = aging_interval;
}

/* Tests use a fake clock so TTL behaviour is predictable. Pass -1 for real time. */
void cache_set_manual_time(Cache *cache, double now)
{
    if (cache != NULL)
        cache->manual_time = now;
}

/*
 * Benchmark helper: split a text of keys ("a b c ...") and access them in
 * order. Only the access loop is timed, so parsing cost is excluded.
 * Returns elapsed seconds, or -1 on error.
 */
double cache_run_sequence(Cache *cache, const char *keys_text)
{
    if (cache == NULL || keys_text == NULL)
        return -1;
    char *text = copy_string(keys_text);
    char **keys = malloc((strlen(keys_text) / 2 + 1) * sizeof(char *));
    if (text == NULL || keys == NULL) {
        free(text);
        free(keys);
        return -1;
    }
    int count = 0;
    for (char *token = strtok(text, " ,\t\r\n"); token != NULL; token = strtok(NULL, " ,\t\r\n"))
        keys[count++] = token;              /* tokens point into `text` */

    double start = time_now();
    for (int i = 0; i < count; i++)
        cache_access(cache, keys[i]);
    double elapsed = time_now() - start;

    free(keys);
    free(text);
    return elapsed;
}

const char *cache_policy_name(int policy)
{
    switch (policy) {
    case POLICY_LRU:           return "LRU";
    case POLICY_LFU:           return "LFU";
    case POLICY_SECOND_CHANCE: return "Second Chance";
    case POLICY_ADAPTIVE:      return "Adaptive";
    default:                   return "Unknown";
    }
}
