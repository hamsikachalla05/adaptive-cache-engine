/*
 * adaptive.c - rule-based adaptive policy selection.
 *
 * 1. Every request key is written into a ring buffer (the "window") that holds
 *    the last window_size keys.
 * 2. Every eval_interval requests, the window is replayed, in order, against
 *    three brand-new empty caches (LRU, LFU, Second Chance) of the same
 *    capacity. Each replay gives a hit rate.
 * 3. If the best policy beats the current one by MORE than `threshold`
 *    percentage points, the cache switches to it; otherwise it stays put.
 *    The threshold stops the cache flip-flopping when results are close.
 * 4. Switching = migration: entries are copied from the old structure into a
 *    new one (least valuable first), keeping values and expiry times.
 *
 * Two evaluation schedules:
 *  - FIXED (original): evaluate exactly every eval_interval requests.
 *  - DYNAMIC (optional): the gap between evaluations doubles each time the
 *    policy is kept (stable workload, up to 8 x eval_interval), and goes back to
 *    eval_interval after a switch. Between evaluations the LIVE hit rate is
 *    watched: if it falls more than `threshold` points below the previous
 *    period's rate, an early evaluation runs immediately.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cache.h"

/* (Re)configure the window and rules. Also clears all adaptive history. */
int cache_configure_adaptive(Cache *cache, int window_size, int eval_interval, double threshold)
{
    if (cache == NULL || window_size < 1 || eval_interval < 1 || threshold < 0)
        return 0;
    char *window = calloc(window_size, MAX_KEY_LEN);
    if (window == NULL)
        return 0;
    free(cache->window);
    cache->window = window;
    cache->window_size = window_size;
    cache->window_count = 0;
    cache->window_next = 0;
    cache->eval_interval = eval_interval;
    cache->threshold = threshold;
    cache->since_eval = 0;
    cache->switches = 0;
    cache->evaluations = 0;
    cache->eval_seconds = 0;
    cache->history_count = 0;
    cache->current_interval = eval_interval;
    cache->period_hits = 0;
    cache->period_requests = 0;
    cache->reference_rate = -1;            /* no previous period yet */
    cache->early_evaluations = 0;
    memset(cache->last_rates, 0, sizeof(cache->last_rates));
    snprintf(cache->reason, sizeof(cache->reason),
             "No evaluation yet: waiting for %d requests", eval_interval);
    return 1;
}

/* 1 = dynamic evaluation interval, 0 = original fixed interval. */
void cache_set_adaptive_dynamic(Cache *cache, int on)
{
    if (cache == NULL || !cache->adaptive)
        return;
    cache->dynamic = on ? 1 : 0;
    cache->current_interval = cache->eval_interval;
}

/* Replay the window against a fresh cache of `policy` and return its hit rate (%). */
static double replay_hit_rate(Cache *source, int policy)
{
    Cache *simulated = cache_create(policy, source->capacity, 0);   /* empty, no TTL */
    if (simulated == NULL)
        return 0;
    cache_set_lfu_aging(simulated, source->lfu_aging_interval);    /* same LFU variant */

    /* the oldest key sits window_count positions behind window_next */
    int start = (source->window_next - source->window_count + source->window_size)
                % source->window_size;
    for (int i = 0; i < source->window_count; i++) {
        int index = (start + i) % source->window_size;
        cache_access(simulated, source->window + index * MAX_KEY_LEN);
    }
    double rate = 100.0 * simulated->hits / source->window_count;
    cache_free(simulated);
    return rate;
}

static void remember_switch(Cache *cache, int from, int to, double rates[])
{
    if (cache->history_count == MAX_HISTORY) {           /* full: drop the oldest */
        memmove(&cache->history[0], &cache->history[1], (MAX_HISTORY - 1) * sizeof(SwitchRecord));
        cache->history_count--;
    }
    SwitchRecord *record = &cache->history[cache->history_count++];
    record->request_number = cache->hits + cache->misses + 1;
    record->from_policy = from;
    record->to_policy = to;
    memcpy(record->hit_rates, rates, NUM_POLICIES * sizeof(double));
    record->hits_before = cache->hits;
}

static void evaluate(Cache *cache, int early)
{
    double start = time_now();
    double rates[NUM_POLICIES];
    int current = cache->policy;
    int best = current;                    /* ties keep the current policy */
    int switched = 0;

    /* Close the current period: its live hit rate becomes the new reference. */
    cache->since_eval = 0;
    if (cache->period_requests > 0)
        cache->reference_rate = 100.0 * cache->period_hits / cache->period_requests;
    cache->period_hits = 0;
    cache->period_requests = 0;
    if (early)
        cache->early_evaluations++;

    for (int p = 0; p < NUM_POLICIES; p++) {
        rates[p] = replay_hit_rate(cache, p);
        if (rates[p] > rates[best])
            best = p;
    }
    memcpy(cache->last_rates, rates, sizeof(rates));
    cache->evaluations++;
    double gain = rates[best] - rates[current];

    if (best != current && gain > cache->threshold) {
        snprintf(cache->reason, sizeof(cache->reason),
                 "Switched %s -> %s: %.1f%% vs %.1f%% on the last %d requests (+%.1f pts > %.1f threshold)",
                 cache_policy_name(current), cache_policy_name(best), rates[best], rates[current],
                 cache->window_count, gain, cache->threshold);
        remember_switch(cache, current, best, rates);
        cache_migrate(cache, best);
        cache->switches++;
        switched = 1;
    } else if (best == current) {
        snprintf(cache->reason, sizeof(cache->reason),
                 "Kept %s: it had the best replay hit rate (%.1f%%) on the last %d requests",
                 cache_policy_name(current), rates[current], cache->window_count);
    } else {
        snprintf(cache->reason, sizeof(cache->reason),
                 "Kept %s: %s was better by only %.1f pts (threshold %.1f)",
                 cache_policy_name(current), cache_policy_name(best), gain, cache->threshold);
    }

    /* Dynamic schedule: back off while stable, check often again after a change. */
    if (cache->dynamic) {
        if (switched || early)
            cache->current_interval = cache->eval_interval;
        else if (cache->current_interval < 8 * cache->eval_interval)
            cache->current_interval *= 2;
        size_t used = strlen(cache->reason);
        snprintf(cache->reason + used, sizeof(cache->reason) - used, "%s. Next check in %d requests.",
                 early ? " (early check: live hit rate dropped)" : "", cache->current_interval);
    }
    trace_add(cache->tracing ? cache->trace : NULL, "ADAPTIVE: %s", cache->reason);
    cache->eval_seconds += time_now() - start;
}

/* Dynamic mode only: has the live hit rate fallen clearly below the last period's? */
static int hit_rate_dropped(Cache *cache)
{
    int min_requests = cache->eval_interval / 2 > 0 ? cache->eval_interval / 2 : 1;
    if (cache->reference_rate < 0 || cache->period_requests < min_requests)
        return 0;                          /* not enough data to judge */
    double live_rate = 100.0 * cache->period_hits / cache->period_requests;
    return live_rate < cache->reference_rate - cache->threshold;
}

/* Called by cache_get() BEFORE the lookup, for every request in adaptive mode. */
void adaptive_record_request(Cache *cache, const char *key)
{
    copy_key(cache->window + cache->window_next * MAX_KEY_LEN, key);
    cache->window_next = (cache->window_next + 1) % cache->window_size;   /* ring buffer */
    if (cache->window_count < cache->window_size)
        cache->window_count++;

    cache->since_eval++;
    if (cache->since_eval >= cache->current_interval)
        evaluate(cache, 0);                /* scheduled evaluation */
    else if (cache->dynamic && hit_rate_dropped(cache))
        evaluate(cache, 1);                /* early evaluation */
}

/* Called by cache_get() AFTER the lookup: keeps the live hit rate of this period. */
void adaptive_record_result(Cache *cache, int hit)
{
    cache->period_requests++;
    cache->period_hits += hit;
}

/* qsort comparator: lower frequency first, then older last_used first. */
static int compare_lfu_value(const void *a, const void *b)
{
    const EntryInfo *x = a, *y = b;
    if (x->frequency != y->frequency)
        return x->frequency < y->frequency ? -1 : 1;
    if (x->last_used != y->last_used)
        return x->last_used < y->last_used ? -1 : 1;
    return 0;
}

/*
 * Move every live entry into a new structure of `new_policy`.
 * Order: least valuable first, so the most valuable entry is inserted last and
 * ends up as "most recent" in the new policy:
 *   from LRU: tail -> head      from LFU: (frequency, last_used) ascending
 *   from Second Chance: circular order starting at the clock hand
 * New metadata: LRU order = insertion order, LFU frequency = 1,
 *               Second Chance ref bit = 1 and hand = 0.
 * Values and expire_at timestamps are preserved; already-expired entries are dropped.
 */
int cache_migrate(Cache *cache, int new_policy)
{
    if (cache == NULL || new_policy < 0 || new_policy >= NUM_POLICIES)
        return 0;
    int capacity = cache->capacity;
    EntryInfo *snapshot = malloc(capacity * sizeof(EntryInfo));
    EntryInfo *ordered = malloc(capacity * sizeof(EntryInfo));
    if (snapshot == NULL || ordered == NULL) {
        free(snapshot);
        free(ordered);
        return 0;
    }

    int n = cache_snapshot(cache, snapshot, capacity);
    int count = 0;
    if (cache->policy == POLICY_LRU) {
        for (int i = n - 1; i >= 0; i--)            /* snapshot is MRU first */
            ordered[count++] = snapshot[i];
    } else if (cache->policy == POLICY_LFU) {
        for (int i = 0; i < n; i++)
            if (snapshot[i].in_use)
                ordered[count++] = snapshot[i];
        qsort(ordered, count, sizeof(EntryInfo), compare_lfu_value);
    } else {
        int hand = ((SecondChanceCache *)cache->instance)->hand;
        for (int k = 0; k < n; k++) {
            int i = (hand + k) % n;                 /* walk the circle from the hand */
            if (snapshot[i].in_use)
                ordered[count++] = snapshot[i];
        }
    }

    /* Keep the old structure alive: `ordered` still points at its values. */
    int old_policy = cache->policy;
    void *old_instance = cache->instance;
    int tracing = cache->tracing;
    cache->tracing = 0;                             /* don't trace the internal re-inserts */
    if (policy_create(cache, new_policy) == NULL) {
        cache->policy = old_policy;                 /* allocation failed: keep old */
        cache->instance = old_instance;
        cache_set_tracing(cache, tracing);
        free(snapshot);
        free(ordered);
        return 0;
    }

    double now = cache_now(cache);
    for (int i = 0; i < count; i++) {
        if (is_expired(ordered[i].expire_at, now)) {
            cache->expirations++;
            continue;
        }
        policy_put(cache, ordered[i].key, ordered[i].value, ordered[i].expire_at);
    }
    policy_free(old_policy, old_instance);           /* values were copied, free the old */
    cache_set_tracing(cache, tracing);
    free(snapshot);
    free(ordered);
    return 1;
}

const char *cache_adaptive_reason(Cache *cache)
{
    return cache == NULL ? "" : cache->reason;
}

int cache_switch_history(Cache *cache, SwitchRecord *out, int max)
{
    if (cache == NULL || out == NULL)
        return 0;
    int count = cache->history_count < max ? cache->history_count : max;
    memcpy(out, cache->history, count * sizeof(SwitchRecord));
    return count;
}
