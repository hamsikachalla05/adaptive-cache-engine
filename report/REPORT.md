# Adaptive Cache Management and Performance Optimization Engine

## A Project-Based Learning Report

**Submitted in partial fulfilment of the requirements for the course**
**Data Structures and Algorithms (Project-Based Learning)**

**Bachelor of Engineering in Computer Science and Engineering (Artificial Intelligence and Machine Learning)**

| | |
|---|---|
| Student name(s) | [Student Name 1], [Student Name 2], [Student Name 3] |
| USN(s) | [USN 1], [USN 2], [USN 3] |
| Guide | [Guide Name], [Designation] |
| Department | [Department of Computer Science and Engineering (AI & ML)] |
| Institution | [College Name], [City] |
| Academic year | [2026–2027] |

<!-- pagebreak -->

## 1. Abstract

Caches keep a small amount of frequently needed data in fast storage. When a cache is full, a
*replacement policy* must decide which entry to discard. The quality of that decision depends on the
access pattern, and no single policy is best for every pattern. This project implements a reusable caching engine in C with
three replacement policies built from first principles:

* Least Recently Used (LRU), using a hash table and a doubly linked list.
* Least Frequently Used (LFU), using a hash table and frequency counters with recency tie-breaking.
* Second Chance (the Clock algorithm), using a circular array, reference bits and a clock pointer.

The engine adds lazy time-to-live (TTL) expiration and a deterministic, rule-based adaptive mechanism.
The adaptive mechanism periodically replays a window of recent requests against all three policies,
and switches only when another policy is better by more than a configurable threshold. Two optional
optimizations were then added and compared against the originals: LFU frequency aging, and a dynamic
evaluation schedule for the adaptive engine. The C library is exposed to Python through `ctypes`,
served by a Flask backend, and visualised in a dashboard that draws the real C data structures.

Benchmarks used six synthetic workloads, 50,000 requests each, three random seeds and identical
inputs for every policy:
* LRU reached 97.0% hits on a recency-heavy workload, where standard LFU managed only 11.8%.
* LFU led on frequency-heavy (62.5%) and mixed (43.3%) workloads.
* LFU aging raised LFU's recency hit rate to 77.2%, but cost 3.7 points on the mixed workload.
* The dynamic schedule reduced adaptive evaluations by 66–86% and adaptive execution time by
  1.8–2.9×, at a cost of up to 3.7 hit-rate points on shifting workloads.

All 122 C test checks and 14 Python tests pass. A static analyzer and a custom allocation checker
reported no memory errors after one defensive fix.

## 2. Introduction

Almost every layer of a computer system uses caching:
* CPU caches hold recently used memory lines.
* Operating systems keep pages in RAM.
* Databases hold disk blocks in buffer pools.
* Web applications keep the results of expensive queries or API calls.

Caching works because real programs show *locality of reference*. Recently used items tend to be used
again soon (temporal locality), and some items are much more popular than others.

A cache has fixed capacity, so the central algorithmic question is which item to evict when a new
one must be stored. Belady showed that the optimal choice is the item whose next use lies furthest in
the future [1]. That requires knowledge of the future, so practical systems approximate it from the
past: LRU assumes recent use predicts future use, LFU assumes frequent use does, and Clock
approximates LRU cheaply with one bit per entry [2][3][4].

This project builds these policies in C as a small, reusable library, measures them under controlled
workloads, and explores whether a simple rule-based engine can pick a good policy automatically. The
emphasis throughout is on clear, explainable data structures rather than on production-level
complexity.

## 3. Problem Statement

Design and implement a cache management engine that:

1. implements the LRU, LFU and Second Chance replacement policies in C, with efficient lookup;
2. supports optional TTL expiration;
3. selects a suitable replacement policy automatically from recent request patterns, using a deterministic rule;
4. can be reused by other applications through a small interface;
5. measures hit rate, execution time, evictions, memory overhead and adaptive overhead on
   identical workloads;
6. visualises the internal data structures so that their behaviour can be explained.

## 4. Motivation and Need for the Project

* **One policy does not fit all.** LRU fails on large sequential scans. LFU fails when popularity
  shifts over time, because stale counts keep old items cached. A system that serves changing traffic
  benefits from knowing which policy suits its current pattern.
* **DSA in practice.** Caches are a compact, realistic application of hashing, linked lists,
  circular queues and amortised analysis, all of which are central topics of the DSA course.
* **Measurable engineering.** Caching produces numbers that can be measured honestly (hit rate,
  latency, overhead), so design decisions can be judged by evidence instead of claims.
* **Explainability.** Visualising the structures turns abstract pointer operations into something
  that can be demonstrated and defended during a viva.

## 5. Project Objectives

1. Implement LRU with average O(1) get, put and eviction using a hash table and a doubly linked list.
2. Implement LFU with frequency counters and least-recently-used tie-breaking, using a simple linear
   eviction scan, and document its real complexity.
3. Implement Second Chance with a circular array, reference bits and a clock hand.
4. Add lazy TTL expiration, tracked separately from capacity evictions.
5. Build a rule-based adaptive engine with a switching threshold and safe migration of cached entries.
6. Add, and honestly evaluate, two optimizations: LFU aging and a dynamic adaptive evaluation schedule.
7. Expose the engine through a thin Python wrapper and a Flask backend; provide a reuse example.
8. Benchmark all policies on identical workloads and report actual measurements.
9. Test correctness with standalone C tests, Python/Flask tests and memory checks.

## 6. Background and Literature Review

**Optimal replacement.** Belady's MIN algorithm evicts the block used furthest in the future and is
provably optimal, but it is not implementable online [1]. It serves as the theoretical yardstick for
all practical policies.

**LRU.** LRU evicts the entry unused for the longest time. Operating-systems texts present it as a
good approximation of MIN for programs with temporal locality, and note that an exact implementation
needs either timestamps or an ordered list updated on every access [3][4]. The standard software
implementation combines a hash map with a doubly linked list [5].

**LFU and aging.** LFU evicts the least frequently used entry. Its known weakness is that historical
counts never decrease, so formerly popular items pollute the cache. Tanenbaum describes an *aging*
technique for page replacement in which counters are periodically shifted right (halved), so recent
behaviour dominates [4]. LRFU formalises a spectrum between recency and frequency [9]. TinyLFU uses
a periodic halving ("reset") of approximate frequency counters for the same reason [10]. Our optional
aging follows this halving idea in its simplest exact form.

**Clock / Second Chance.** The Clock algorithm, introduced in the Multics paging work [2], keeps a
reference bit per frame. A circular hand clears set bits and evicts the first frame whose bit is
already clear. It approximates LRU at a fraction of the bookkeeping cost and is widely used for page
replacement [3][4].

**Adaptive and hybrid policies.** LRU-K [7] considers the K-th most recent reference. LIRS [8] uses
inter-reference recency. ARC [6] adapts online between recency and frequency lists using ghost
entries. These designs are more powerful but considerably more complex. This project deliberately
uses a simpler, explainable form of adaptivity: it measures candidate policies on a replay of recent
requests and switches using a threshold rule.

## 7. Existing System and Proposed System

**Existing approach.** Typical applications either use a single fixed policy (often LRU, as in many
language libraries and frameworks) or depend on external caching servers. A fixed policy behaves well
only on the workloads it suits. Library caches are usually black boxes, unsuitable for studying the
underlying data structures.

**Proposed system.**
* A standalone C library containing three policies behind one interface, with TTL and statistics.
* A rule-based adaptive mode that compares the policies on recent traffic and switches with hysteresis
  (a threshold), migrating entries safely.
* Optional LFU aging and a dynamic evaluation schedule, each kept switchable so it can be compared
  with the original.
* A thin Python wrapper usable by any Python application, plus a Flask dashboard that visualises the
  real C structures and runs benchmarks.

| Aspect | Existing (fixed policy) | Proposed |
|---|---|---|
| Policy choice | chosen in advance | measured on recent requests, switched by rule |
| Insight into internals | none | live visualisation from C snapshots and traces |
| Evaluation | rarely measured | built-in benchmark, identical inputs, CSV export |
| Complexity | hidden | documented and explainable |

## 8. Hardware and Software Requirements

**Hardware used for development and measurement:** Intel Core Ultra 7 155H, 16 GB RAM, Windows 11 Pro
(64-bit). Any 64-bit machine able to run gcc and Python is sufficient.

| Software | Version used | Purpose |
|---|---|---|
| gcc (MSYS2 UCRT64) | 16.1.0 | compiling the C library, tests and static analysis (`-fanalyzer`) |
| Python | 3.14.7 | wrapper, backend, benchmarks |
| Flask | 3.1.3 | HTTP backend |
| Chart.js (CDN) | 4.4.1 | dashboard charts |
| matplotlib | 3.11.2 | report charts and diagrams |
| python-docx, Microsoft Word | — | report generation (DOCX, PDF) |
| Microsoft Edge (headless) | — | dashboard screenshots |
| Linux alternative | gcc, Python 3 | `build.sh`, `check_memory.sh` (adds ASan/Valgrind) |

## 9. System Architecture

![Figure 1: System architecture](../docs/figures/architecture.png)

The system has four layers:

1. **C core (`core/`).**
   * `cache.c`: the public API. It validates input, applies TTL, keeps statistics and the trace, and
     forwards calls to the active policy.
   * `lru.c`, `lfu.c` and `second_chance.c`: the three policies.
   * `hashtable.c`: shared by all policies.
   * `adaptive.c`: policy selection and migration.
2. **Python wrapper (`cache_engine.py`).** Loads the shared library with `ctypes`, declares each C
   function signature, and mirrors three C structures (`EntryInfo`, `CacheStats`, `SwitchRecord`).
   It contains no caching logic.
3. **Flask backend (`app.py`).** Exposes JSON endpoints for the simulator, the benchmark and the API
   caching demonstration. `workloads.py` generates deterministic request sequences.
4. **Dashboard (`static/`).** Vanilla JavaScript that only draws what the backend returns: C snapshots,
   traces, statistics and switch history. No cache algorithm is implemented in JavaScript.

## 10. Data Structures Used

| Data structure | Where | Why |
|---|---|---|
| Hash table with separate chaining (djb2 hash, 2 × capacity buckets) | `hashtable.c`, all policies | O(1) average key → node lookup |
| Doubly linked list with sentinel head/tail | `lru.c` | O(1) unlink and move-to-front; order = recency |
| Array of entries with counters | `lfu.c` | frequency and last-use time per entry; simple scan for victim |
| Circular array with reference bits and a hand index | `second_chance.c` | Clock sweep with `hand = (hand + 1) % capacity` |
| Ring buffer of keys | `adaptive.c` | last *W* requests for replay |
| Fixed arrays of structs | `EntryInfo`, `SwitchRecord` | snapshots for visualisation and migration |

**Sizes on the 64-bit build** (from `sizeof`):
* `LRUNode`: 96 bytes (64-byte key array, value pointer, expiry, prev and next).
* `LFUEntry`: 104 bytes.
* `SCSlot`: 88 bytes.
* `HashNode`: 80 bytes.

Value strings are allocated separately with `malloc`, sized to the value.

![Figure 2: LRU = hash table + doubly linked list (state after A B C D A E, capacity 4)](../docs/figures/lru_structure.png)

## 11. Algorithm Design and Pseudocode

### 11.1 Common request path

![Figure 3: Request flow for one access](../docs/figures/request_flow.png)

```
ACCESS(key):
    result = GET(key)                     # HIT, MISS or EXPIRED
    if result != HIT:
        PUT(key, load_from_backing_store(key))
```

### 11.2 LRU

```
GET(key):
    node = table[key]
    if node is null: return MISS
    if node.expired(now): unlink(node); delete; return EXPIRED
    unlink(node); push_front(node)        # most recently used
    return HIT

PUT(key, value):
    if key in table: update value; move to front; return
    if size == capacity:
        victim = tail.prev                # least recently used
        unlink(victim); table.remove(victim.key); free(victim)
    node = new node(key, value); push_front(node); table[key] = node
```

`unlink` is two pointer writes (`node.prev.next = node.next; node.next.prev = node.prev`).
`push_front` is four. Because of the sentinels, neither ever meets a NULL neighbour.

**Dry run** (capacity 3): A, B, C fill the list as C B A. Then A hits and moves to the front (A C B).
Then D misses: B, the tail, is evicted, giving D A C.
Appendix B gives complete frame-by-frame tables for LRU, LFU and Second Chance on the textbook
reference string `7 0 1 2 0 3 0 4 2 3 0 3 2`.

### 11.3 LFU (with optional aging)

```
GET(key):
    if aging_interval > 0 and ++lookups % aging_interval == 0:
        for each entry: frequency = max(1, frequency / 2)
    e = table[key]; if null: return MISS
    if expired: free slot; return EXPIRED
    e.frequency++; e.last_used = ++tick; return HIT

PUT(key, value):                          # new key
    if size == capacity:
        victim = entry with min (frequency, last_used)   # linear scan
        free victim
    slot.frequency = 1; slot.last_used = ++tick
```

**Dry run** (capacity 3): `A A A B C D`. Standard LFU leaves A with frequency 3, and B and C at 1. D
causes a tie between B and C, and the older one, B, is evicted. With aging every 4 lookups, A is
halved to 1 before B arrives, so A, the stale key, is evicted instead. Both cases are covered by
the C tests.

### 11.4 Second Chance (Clock)

![Figure 4: Second Chance: circular array, reference bits and clock hand](../docs/figures/clock.png)

```
GET(key):  if found and not expired: slot.ref = 1; return HIT

PUT(key, value):                          # new key
    if an empty slot exists: use it       # hand does not move
    else loop:
        s = slots[hand]
        if s.ref == 1: s.ref = 0; hand = (hand + 1) % capacity     # second chance
        else: evict s; hand = (hand + 1) % capacity; use s; break
    slot.ref = 1
```

**Dry run** (capacity 3): `A B C D B E`.
* A, B and C fill slots 0–2 with ref = 1.
* D finds every bit set. The hand clears all three, wraps to slot 0 and evicts A; D goes into slot 0
  and the hand moves to 1.
* B hits and its ref is set back to 1.
* E arrives. B (ref 1) is cleared and gets a second chance; C (ref 0) is evicted and E takes slot 2.
  The hand wraps to 0.

The loop always ends within capacity + 1 steps.

## 12. Time and Space Complexity Analysis

| Operation | LRU | LFU | LFU + aging | Second Chance |
|---|---|---|---|---|
| get (hit/miss) | O(1) avg | O(1) avg | O(1) avg + O(capacity) every N lookups | O(1) avg |
| put, no eviction | O(1) avg | O(capacity) free-slot scan | same | O(capacity) free-slot scan |
| eviction | O(1) | O(capacity) scan | O(capacity) scan | O(capacity) worst case (one lap) |
| space | O(capacity): 2 pointers/entry | O(capacity): 2 counters/entry | same + 2 ints | O(capacity): 1 int/entry |

* **Hash table:** O(1) average with a load factor ≤ 0.5, O(n) worst case. The worst case is forced in
  a test that uses 1 bucket.
* **Adaptive evaluation:** O(W) per evaluation (three replays of a window of W keys, each access O(1)
  to O(capacity)), plus O(capacity log capacity) for an LFU migration sort.
* **Fixed schedule:** about 3W/I replayed accesses per real request (W = window, I = interval).
* **Dynamic schedule:** while stable, the gap doubles up to 8I, so the per-request overhead falls
  towards 3W/(8I).
* **The early-drop check:** O(1) per request.

## 13. Adaptive Policy Selection Methodology

![Figure 5: Adaptive engine with the optional dynamic schedule](../docs/figures/adaptive_flow.png)

1. **Window.** Every request key is written into a ring buffer of the last *W* keys.
2. **Evaluation.** The window is replayed, in order, into three newly created empty caches (LRU, LFU,
   Second Chance) with the same capacity and no TTL. All three therefore see identical sequences
   and identical starting conditions. Each replay yields a hit rate.
3. **Rule.** Let *best* be the policy with the highest replay hit rate. The engine switches only if
   `rate(best) − rate(current) > threshold` (default 5 percentage points). Ties and small gains keep
   the current policy, which prevents oscillation. The decision and its reason are stored and shown
   on the dashboard.
4. **Migration.** The current entries are taken from a snapshot and ordered *least valuable first*:
   * from LRU: tail → head;
   * from LFU: ascending (frequency, last_used);
   * from Second Chance: circular order starting at the hand.

   They are inserted in that order into a new structure, so the most valuable entry ends up most
   recent. Values and absolute expiry times are preserved, and entries already expired are dropped.
   New metadata: LFU counts start at 1, reference bits at 1, the hand at 0. The old structure is freed
   only after all values have been copied.
5. **Dynamic schedule (optional).**
   * **Interval grows while stable.** After an evaluation that keeps the policy, the next interval
     doubles, up to 8 × base. Repeated "keep" decisions suggest a stable workload, so checking soon
     would very likely give the same answer.
   * **Interval resets after a change.** After a switch, the interval returns to the base so the new
     choice is confirmed quickly.
   * **Early check on a hit-rate drop.** Between evaluations the live hit rate is compared with the
     previous period's rate. If it falls by more than the threshold after at least half an interval
     of requests, an early evaluation runs and the interval also resets. A falling hit rate is the
     cheapest signal that the pattern has changed: one division per request, against three full
     replays.

The mechanism is deterministic and rule-based. It involves no learning or training.

## 14. System Implementation

* **C library (about 2,200 lines including tests).**
  * Public API (`cache.h`): `cache_create`, `cache_get`, `cache_put`, `cache_delete`, `cache_access`,
    `cache_reset`, `cache_get_stats`, `cache_snapshot`, `cache_free`, `cache_set_ttl`,
    `cache_configure_adaptive`, `cache_set_adaptive_dynamic` and `cache_set_lfu_aging`.
  * Every policy appends readable lines to a trace buffer (for example `SECOND CHANCE: hand at slot 1
    ('B') ref 1 -> 0`). The dashboard displays this trace. Tracing is disabled during benchmarks.
* **TTL.** `put` stores `expire_at = now + ttl` using a monotonic clock (`QueryPerformanceCounter` on
  Windows, `clock_gettime` on Linux). `get` treats an expired entry as a miss, removes it, and counts
  it as an expiration, not an eviction. There is no background thread. Tests use a manual clock.
* **Visualisation data from C.** Snapshots mark the entry that would be evicted next (`next_victim`).
  Switch records store the live hit count, from which the backend builds the Gantt-style policy
  timeline.
* **Python wrapper.** About 200 lines. A `Cache` class with `get`, `put`, `delete`, `access`, `stats`,
  `snapshot`, `trace`, `configure_adaptive(dynamic=…)` and the `lfu_aging` option.
* **Backend.** Flask endpoints:
  * `/api/sim/*`: step-by-step simulator with tracing enabled;
  * `/api/benchmark`: identical sequence for six modes; only the C loop is timed, median of
    repeats, chunked to record hit rate over time;
  * `/api/demo/*`: API caching demonstration with an explicitly artificial delay.
* **Reuse.** `examples/flask_api_cache_example.py` shows another Flask app caching its responses
  with the library in about 15 lines.
* **Dashboard.** Dark theme with fixed colours:
  * status: green hit, red miss, amber eviction, pink expiration;
  * policy: blue LRU, orange LFU, cyan Second Chance, violet adaptive.
* **Step history and pacing.** Below the structure view, the simulator keeps a table with one row per
  request: every frame's contents afterwards (with frequency or reference bit, and the clock hand
  underlined), the result, the evicted key and notes such as a policy switch. Each row is built from
  the C snapshot returned for that request. For live explanation, Play waits 2.5 s between requests by
  default (adjustable 0.5–5 s), and the clock hand pauses on each slot it inspects. Step advances one
  request per click.
* **Frame-by-frame trace generator.** `trace_tables.py` produces the same kind of table as a document
  (`docs/FRAME_TRACES.md`) by running sequences through the C engine. Appendix B reproduces three of
  these tables.

## 15. Flowcharts and Architecture Diagrams

Figures 1–5 above show:
* the architecture (Figure 1);
* the LRU structure (Figure 2);
* the request flow (Figure 3);
* the Clock structure (Figure 4);
* the adaptive engine with its dynamic schedule (Figure 5).

They are generated by `report/diagrams.py`, so they can be regenerated after code changes.

## 16. Testing and Validation

**Standalone C tests** (`core/test_cache.c`) use small, hand-traceable sequences. Latest run:
**122 checks, 0 failed**.

| Test group | What is verified |
|---|---|
| Hash collisions | 1-bucket table: get through the chain; remove the head, middle and tail; overwrite |
| Empty cache / capacity one | misses on empty; capacity 1 evicts correctly (all policies) |
| Repeated requests, overflow, duplicates | 1 miss + 4 hits; 5 keys into 3 → 2 evictions; update is not an eviction |
| LRU node movement | exact list order after each step; prev links consistent with next links |
| LFU frequency and ties | counts increment; tie broken by least recent use |
| LFU aging | aging evicts the stale key; minimum 1; setting survives reset |
| Second Chance | new ref = 1; hit sets ref; all-bits-set sweep; wraparound of the hand |
| Next-victim prediction | 3,000 random requests per policy: predicted victim = actual eviction |
| TTL | hit before expiry, EXPIRED at expiry, counted separately; TTL 0 never expires |
| Adaptive switching | LRU → LFU on a hot-key-plus-scan pattern; equal results keep the policy |
| Dynamic schedule | stable: 4 evaluations instead of 20, interval capped at 8×; hit-rate drop → early evaluation |
| Migration | values and expiry preserved; LRU order respected; expired entries dropped |
| Invalid inputs | capacity 0, unknown policy, negative TTL, NULL/empty/long/space keys, NULL value |
| Memory and consistency | 20,000 random operations: hash count = size ≤ capacity; 2,000 create/free rounds |

**Python and Flask tests** (`tests/test_python.py`): **14 tests, all passing**. They cover wrapper
get/put/delete, eviction order, values containing quotes, real-clock TTL, invalid input, adaptive
runs, aging and dynamic modes through the wrapper, every endpoint, a hand-traced custom benchmark,
the policy-timeline segments, and the API demo's HIT/MISS/EXPIRED/NO CACHE behaviour.

**Memory checking.**
* The installed MinGW gcc has no AddressSanitizer runtime.
* `gcc -fanalyzer` (static path analysis) reported one possible NULL dereference in `lfu_put`. It
  cannot happen while the size counter is correct, but it is now guarded, as is the matching path in
  `sc_put`. After the fix there are no warnings.
* A custom allocation checker (`core/memcheck.c`) wraps every `malloc`/`calloc`/`free` in the test
  build, using magic headers and guard bytes. Result: **166,276 allocations, 166,276 frees,
  0 leaks, 0 double/invalid frees, 0 overflows**.
* The static analyzer itself was validated on a separate file containing a deliberate double free
  and a deliberate leak, and it reported both.

**Frontend integration.** Each scripted demo (`?demo=lru|lfu|sc|adaptive|bench|api`) was rendered in
headless Edge against the running backend. The screenshots in Section 18 are those renders.
The Step history table was checked in the browser against the engine's own state: in the Second
Chance scenario `A B C D E B F` (5 frames), every row matched the C snapshot. The final row shows the
full sweep that evicts A and leaves the hand on slot 1. The playback delay was also checked: after
2 s of Play at the default 2.5 s pause, exactly one request had run.

## 17. Results and Performance Analysis

**Method.**
* Six workloads (Table below) at capacity 50, 50,000 requests and a 500-key universe.
* Adaptive window = interval = 500, threshold 5 points, LFU aging every 500 lookups.
* Each run is repeated 5 times and the median taken; results are averaged over seeds 42, 7 and 2026.
* Only the C access loop is timed. Memory figures are `sizeof`-based *estimates*.

| Workload | Definition |
|---|---|
| recency | sliding working set of 50 keys drifting across the key space |
| frequency | stable Zipf-like popularity (weight 1/rank) |
| uniform | all keys equally likely |
| sequential | loop over all 500 keys |
| mixed | 70% Zipf keys + 30% one-time scan keys |
| changing | frequency phase → mixed phase → recency phase |

**Hit rate (%)**

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | **97.00** | 11.81 | 77.19 | 96.55 | **97.00** | **97.00** |
| frequency | 53.59 | **62.45** | 61.96 | 52.05 | 57.47 | 56.82 |
| uniform | 10.13 | 9.97 | 10.05 | 10.12 | 10.13 | 10.13 |
| sequential | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 |
| mixed | 31.08 | **43.34** | 39.64 | 29.66 | 40.53 | 36.86 |
| changing | **59.39** | 39.36 | 50.99 | 58.25 | 59.10 | 56.01 |

![Figure 6: Hit rate by workload (mean of 3 seeds)](../docs/charts/hit_rate.png)

**C execution time (ns per request)**

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | 86.9 | 504.0 | 202.6 | 93.4 | 488.7 | 171.6 |
| frequency | 300.6 | 283.6 | 317.2 | 286.6 | 1355.4 | 609.9 |
| uniform | 462.6 | 516.3 | 626.1 | 447.7 | 1966.0 | 744.9 |
| sequential | 489.1 | 546.8 | 555.5 | 449.0 | 1957.6 | 709.9 |
| mixed | 428.3 | 389.7 | 466.3 | 401.2 | 1781.2 | 752.9 |
| changing | 277.6 | 372.4 | 368.8 | 271.1 | 1267.5 | 709.6 |

![Figure 7: C execution time per request](../docs/charts/time.png)

**Observations.**
* LRU and Second Chance are the best choices for recency and changing workloads. Second Chance
  stays within 1.5 points of exact LRU while using the least memory: 16,952 vs 17,544 estimated bytes
  for 50 entries.
* LFU wins when popularity is stable, and resists one-time scans in the mixed workload, but collapses
  on recency (11.8%).
* No policy helps a scan larger than the cache (0%).
* Time per request follows the miss rate more than the policy, because a miss allocates and frees memory.

**Original vs optimized.**

| Workload | LFU → LFU + aging (hit %) | Adaptive fixed → dynamic (hit %) | Evaluations fixed → dynamic | Eval ms fixed → dynamic |
|---|---|---|---|---|
| recency | 11.81 → 77.19 (**+65.38**) | 97.00 → 97.00 (0.00) | 100 → 14 | 18.9 → 3.2 |
| frequency | 62.45 → 61.96 (−0.49) | 57.47 → 56.82 (−0.65) | 100 → 27 | 51.3 → 14.2 |
| uniform | 9.97 → 10.05 (+0.08) | 10.13 → 10.13 (0.00) | 100 → 14 | 78.2 → 11.0 |
| sequential | 0.00 → 0.00 | 0.00 → 0.00 | 100 → 14 | 72.7 → 9.6 |
| mixed | 43.34 → 39.64 (**−3.70**) | 40.53 → 36.86 (**−3.67**) | 100 → 23 | 66.6 → 15.1 |
| changing | 39.36 → 50.99 (**+11.63**) | 59.10 → 56.01 (**−3.09**) | 100 → 34 | 47.4 → 17.3 |

![Figure 8: Adaptive evaluation overhead, fixed vs dynamic schedule](../docs/charts/eval_overhead.png)

* **Dynamic schedule.**
  * Evaluations fell by 66–86% and evaluation time by 63–87%. Adaptive execution time fell 1.8–2.9×
    on every workload.
  * Hit rate was unchanged on stable workloads but lower on mixed (−3.67) and changing (−3.09). A
    gradual change does not always drop the live hit rate by more than 5 points, so it is detected
    only at the next, longer, scheduled check.
  * On one seed of the changing workload the dynamic mode was better (61.25% vs 58.00%), because it
    avoided a switch that hurt the fixed mode.
  * Conclusion: a speed-for-accuracy trade-off, not a pure improvement.
* **LFU aging.**
  * It removes LFU's pathological failure on shifting popularity, but slightly hurts stable
    workloads at an interval of 500.
  * The sensitivity sweep (Figure 9) shows a clear trade-off. Short intervals help shifting
    workloads; long intervals (1000–2500) even beat standard LFU on frequency (64.8% vs 62.2%) and
    mixed (44.5% vs 43.7%) for seed 42.

![Figure 9: LFU aging interval sensitivity (seed 42)](../docs/charts/aging_sensitivity.png)

* **Adaptive vs best single policy.** On average neither adaptive mode beat the best fixed policy
  for a given workload. Their value is reaching close to it without knowing the workload in advance,
  at about 2× (dynamic) to 4× (fixed) the C time of a single policy. On the changing workload with
  base interval 1000 (seed 42), adaptive (fixed) reached 64.9%, above LRU's 59.4%. That is a single
  case, not a general result.

**API caching demonstration** (artificial 250 ms backend delay, LRU, TTL 0.5 s; one recorded run).
* Cache hits took 0.12–0.20 ms server-side, while misses and uncached calls took about 250 ms.
* An entry requested after its TTL had passed showed as EXPIRED and paid the full delay again.
* These latencies measure the Flask handler with a *simulated* delay. They are not real external-API
  latencies, and they are separate from the C execution times above.

## 18. Application Screenshots

![Figure 10: Simulator, LRU: linked list with MRU/LRU tags, next victim and the evicted node](../docs/screenshots/sim_lru.png)

![Figure 11: Simulator, LFU: frequency bars with the next victim marked by C](../docs/screenshots/sim_lfu.png)

![Figure 12: Simulator, Second Chance: after F found every bit set, the hand cleared all bits, evicted A and stopped at slot 1 (B is the next victim)](../docs/screenshots/sim_second_chance.png)

![Figure 13: Simulator, adaptive (dynamic): active policy, replay hit rates and policy timeline](../docs/screenshots/sim_adaptive.png)

![Figure 14: Benchmark: metric cards, charts, hit rate over time, fixed vs dynamic timelines and comparison tables (changing workload, seed 42)](../docs/screenshots/benchmark.png)

![Figure 15: API caching demonstration: cached vs uncached response time and TTL expiry](../docs/screenshots/api_demo.png)

## 19. Real-World Applications

* **Web and API response caching:** the example Flask app caches responses by key with a TTL.
* **Database buffer pools:** LRU and Clock variants decide which disk pages stay in memory [3][7].
* **Operating-system page replacement:** Clock is the classic choice for page frames [2][4].
* **CDN and DNS caches:** TTL-based expiry with capacity-based eviction.
* **Application-level memoisation:** caching the results of expensive computations or model inference.

## 20. Advantages and Limitations

**Advantages**
* All core structures are written from scratch in readable C, with O(1) average lookups.
* One small interface serves three policies, TTL and adaptivity, and is reusable from Python.
* Selection is deterministic, explainable and conservative (switching needs a threshold gain).
* Every optimization is optional and benchmarked against its original, and trade-offs are reported.
* The visualisations are driven by real engine state, which suits teaching and demonstration.

**Limitations**
* Single-threaded; the cache has no locks.
* LFU eviction and empty-slot searches are O(capacity) linear scans.
* The best LFU aging interval and adaptive settings depend on the workload.
* The dynamic schedule detects gradual shifts later, costing some hit rate.
* Expiration is lazy, so expired entries occupy space until accessed or evicted.
* Migration resets policy metadata.
* Results come from synthetic workloads; memory figures are estimates.
* AddressSanitizer was not available on the Windows toolchain used.

## 21. Future Scope

* O(1) LFU using frequency buckets (doubly linked lists per frequency).
* Scan-resistant policies such as ARC [6] or LIRS [8] as additional candidates.
* Evaluating on real traces (web server or database logs) instead of synthetic workloads.
* Thread safety (a mutex per cache) for multi-threaded servers.
* Choosing the aging interval and threshold automatically using the same replay mechanism.
* An optional background sweeper for expired entries.

## 22. Conclusion

The project delivers a working, tested and reusable caching engine in C. It shows how hash tables,
doubly linked lists, counters and circular arrays combine into practical replacement policies.

The measurements confirm the expected behaviour of each policy:
* LRU and Clock suit recency;
* LFU suits stable popularity;
* nothing helps large scans.

They also show that a simple, rule-based adaptive engine can follow the better policy without prior
knowledge of the workload, at a measurable cost.

The two optimizations illustrate engineering trade-offs:
* LFU aging fixes LFU's worst case but slightly hurts its best case.
* The dynamic evaluation schedule makes adaptivity 2–3× cheaper, but reacts more slowly to gradual change.

Keeping each optimization optional, and reporting its measured effect honestly, was as important as
implementing it.

## 23. References

[1] L. A. Belady, "A study of replacement algorithms for a virtual-storage computer," *IBM Systems
Journal*, vol. 5, no. 2, pp. 78–101, 1966.

[2] F. J. Corbató, "A Paging Experiment with the Multics System," MIT Project MAC Report MAC-M-384, 1968.

[3] A. Silberschatz, P. B. Galvin and G. Gagne, *Operating System Concepts*, 10th ed., Wiley, 2018.

[4] A. S. Tanenbaum and H. Bos, *Modern Operating Systems*, 4th ed., Pearson, 2014.

[5] T. H. Cormen, C. E. Leiserson, R. L. Rivest and C. Stein, *Introduction to Algorithms*, 3rd ed.,
MIT Press, 2009.

[6] N. Megiddo and D. S. Modha, "ARC: A Self-Tuning, Low Overhead Replacement Cache," in *Proc. 2nd
USENIX Conference on File and Storage Technologies (FAST)*, 2003.

[7] E. J. O'Neil, P. E. O'Neil and G. Weikum, "The LRU-K page replacement algorithm for database disk
buffering," in *Proc. ACM SIGMOD*, 1993.

[8] S. Jiang and X. Zhang, "LIRS: An efficient low inter-reference recency set replacement policy to
improve buffer cache performance," in *Proc. ACM SIGMETRICS*, 2002.

[9] D. Lee et al., "LRFU: A spectrum of policies that subsumes the least recently used and least
frequently used policies," *IEEE Transactions on Computers*, vol. 50, no. 12, 2001.

[10] G. Einziger, R. Friedman and B. Manes, "TinyLFU: A Highly Efficient Cache Admission Policy,"
*ACM Transactions on Storage*, vol. 13, no. 4, 2017.

[11] Python Software Foundation, "ctypes: A foreign function library for Python," Python 3
documentation. https://docs.python.org/3/library/ctypes.html

[12] Pallets Projects, "Flask documentation." https://flask.palletsprojects.com/

[13] Free Software Foundation, "GCC Static Analyzer options," GCC online documentation.
https://gcc.gnu.org/onlinedocs/gcc/Static-Analyzer-Options.html

[14] Chart.js contributors, "Chart.js documentation." https://www.chartjs.org/docs/

## 24. Appendix A: Reproducing the Results

```
build.bat                      (or: sh build.sh)
build\test_cache.exe           -> 122 checks, 0 failed
check_memory.bat               -> no analyzer warnings; 0 leaks, 0 errors
python -m unittest discover tests
python benchmark.py            -> benchmark_results.json, docs/benchmark_tables.md, docs/charts/
python trace_tables.py         -> docs/FRAME_TRACES.md (frame-by-frame tables)
python report/diagrams.py      -> docs/figures/
python report/build_report.py  -> report/Adaptive_Cache_Engine_Report.docx (+ .pdf via Word)
```

## 25. Appendix B: Frame-by-Frame Traces

Generated by `python trace_tables.py` from the C engine; each row is the state after that request. f = LFU frequency, t = LFU last-use time (smaller = older), r = Second Chance reference bit, Hand = next frame the clock inspects. More traces (all-bits-set sweep, LFU aging, both adaptive modes) are in `docs/FRAME_TRACES.md`.

### B.1 LRU: textbook reference string, 3 frames

Sequence: `7 0 1 2 0 3 0 4 2 3 0 3 2`

| Step | Request | Result | List after (MRU → LRU) | Evicted | What happened |
|---|---|---|---|---|---|
| 1 | 7 | MISS | 7 | — | inserted at front |
| 2 | 0 | MISS | 0 → 7 | — | inserted at front |
| 3 | 1 | MISS | 1 → 0 → 7 | — | inserted at front |
| 4 | 2 | MISS | 2 → 1 → 0 | 7 | inserted at front, tail node removed |
| 5 | 0 | **HIT** | 0 → 2 → 1 | — | moved to front (most recent) |
| 6 | 3 | MISS | 3 → 0 → 2 | 1 | inserted at front, tail node removed |
| 7 | 0 | **HIT** | 0 → 3 → 2 | — | moved to front (most recent) |
| 8 | 4 | MISS | 4 → 0 → 3 | 2 | inserted at front, tail node removed |
| 9 | 2 | MISS | 2 → 4 → 0 | 3 | inserted at front, tail node removed |
| 10 | 3 | MISS | 3 → 2 → 4 | 0 | inserted at front, tail node removed |
| 11 | 0 | MISS | 0 → 3 → 2 | 4 | inserted at front, tail node removed |
| 12 | 3 | **HIT** | 3 → 0 → 2 | — | moved to front (most recent) |
| 13 | 2 | **HIT** | 2 → 3 → 0 | — | moved to front (most recent) |

**Total:** 4 hits, 9 misses, hit rate 30.77%, 6 evictions.

### B.2 LFU: same string, 3 frames

Sequence: `7 0 1 2 0 3 0 4 2 3 0 3 2`

| Step | Request | Result | Frame 0 | Frame 1 | Frame 2 | Evicted | What happened |
|---|---|---|---|---|---|---|---|
| 1 | 7 | MISS | 7 (f=1, t=1) | — | — | — | new entry, f=1 |
| 2 | 0 | MISS | 7 (f=1, t=1) | 0 (f=1, t=2) | — | — | new entry, f=1 |
| 3 | 1 | MISS | 7 (f=1, t=1) | 0 (f=1, t=2) | 1 (f=1, t=3) | — | new entry, f=1 |
| 4 | 2 | MISS | 2 (f=1, t=4) | 0 (f=1, t=2) | 1 (f=1, t=3) | 7 | tie on lowest frequency, oldest t evicted; new entry, f=1 |
| 5 | 0 | **HIT** | 2 (f=1, t=4) | 0 (f=2, t=5) | 1 (f=1, t=3) | — | frequency +1 |
| 6 | 3 | MISS | 2 (f=1, t=4) | 0 (f=2, t=5) | 3 (f=1, t=6) | 1 | tie on lowest frequency, oldest t evicted; new entry, f=1 |
| 7 | 0 | **HIT** | 2 (f=1, t=4) | 0 (f=3, t=7) | 3 (f=1, t=6) | — | frequency +1 |
| 8 | 4 | MISS | 4 (f=1, t=8) | 0 (f=3, t=7) | 3 (f=1, t=6) | 2 | tie on lowest frequency, oldest t evicted; new entry, f=1 |
| 9 | 2 | MISS | 4 (f=1, t=8) | 0 (f=3, t=7) | 2 (f=1, t=9) | 3 | tie on lowest frequency, oldest t evicted; new entry, f=1 |
| 10 | 3 | MISS | 3 (f=1, t=10) | 0 (f=3, t=7) | 2 (f=1, t=9) | 4 | tie on lowest frequency, oldest t evicted; new entry, f=1 |
| 11 | 0 | **HIT** | 3 (f=1, t=10) | 0 (f=4, t=11) | 2 (f=1, t=9) | — | frequency +1 |
| 12 | 3 | **HIT** | 3 (f=2, t=12) | 0 (f=4, t=11) | 2 (f=1, t=9) | — | frequency +1 |
| 13 | 2 | **HIT** | 3 (f=2, t=12) | 0 (f=4, t=11) | 2 (f=2, t=13) | — | frequency +1 |

**Total:** 5 hits, 8 misses, hit rate 38.46%, 5 evictions.

### B.3 Second Chance (Clock): same string, 3 frames

Sequence: `7 0 1 2 0 3 0 4 2 3 0 3 2`

| Step | Request | Result | Frame 0 | Frame 1 | Frame 2 | Hand after | Evicted | What happened |
|---|---|---|---|---|---|---|---|---|
| 1 | 7 | MISS | 7 (r=1) | — | — | 0 | — | empty frame used |
| 2 | 0 | MISS | 7 (r=1) | 0 (r=1) | — | 0 | — | empty frame used |
| 3 | 1 | MISS | 7 (r=1) | 0 (r=1) | 1 (r=1) | 0 | — | empty frame used |
| 4 | 2 | MISS | 2 (r=1) | 0 (r=0) | 1 (r=0) | 1 | 7 | second chance to 7, 0, 1 (bit 1 → 0), then evict first frame with bit 0 |
| 5 | 0 | **HIT** | 2 (r=1) | 0 (r=1) | 1 (r=0) | 1 | — | ref bit set to 1 |
| 6 | 3 | MISS | 2 (r=1) | 0 (r=0) | 3 (r=1) | 0 | 1 | second chance to 0 (bit 1 → 0), then evict first frame with bit 0 |
| 7 | 0 | **HIT** | 2 (r=1) | 0 (r=1) | 3 (r=1) | 0 | — | ref bit set to 1 |
| 8 | 4 | MISS | 4 (r=1) | 0 (r=0) | 3 (r=0) | 1 | 2 | second chance to 2, 0, 3 (bit 1 → 0), then evict first frame with bit 0 |
| 9 | 2 | MISS | 4 (r=1) | 2 (r=1) | 3 (r=0) | 2 | 0 | hand found bit 0, evicted |
| 10 | 3 | **HIT** | 4 (r=1) | 2 (r=1) | 3 (r=1) | 2 | — | ref bit set to 1 |
| 11 | 0 | MISS | 4 (r=0) | 2 (r=0) | 0 (r=1) | 0 | 3 | second chance to 3, 4, 2 (bit 1 → 0), then evict first frame with bit 0 |
| 12 | 3 | MISS | 3 (r=1) | 2 (r=0) | 0 (r=1) | 1 | 4 | hand found bit 0, evicted |
| 13 | 2 | **HIT** | 3 (r=1) | 2 (r=1) | 0 (r=1) | 1 | — | ref bit set to 1 |

**Total:** 4 hits, 9 misses, hit rate 30.77%, 6 evictions.


