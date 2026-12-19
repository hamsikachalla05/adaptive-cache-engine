# Code Explanation (viva preparation)

## Recommended learning order (about 4.5 hours)

1. `core/common.h`, `core/common.c`: constants, `EntryInfo`, small helpers (15 min)
2. `core/hashtable.c`: hashing and chaining, used by every policy (30 min)
3. `core/lru.c`: doubly linked list pointer moves (45 min)
4. `core/lfu.c`: counters, the eviction scan, then `maybe_age()` (40 min)
5. `core/second_chance.c`: circular array, clock hand, `next_victim_slot()` (40 min)
6. `core/cache.c`: public API, TTL, stats, dispatch (30 min)
7. `core/adaptive.c`: window, replay, switching, migration, then the dynamic schedule (50 min)
8. `core/test_cache.c`: re-trace each test by hand (20 min)
9. `core/memcheck.c` and `check_memory.bat` (10 min)
10. `cache_engine.py`, then skim `app.py` (20 min)

**Tip:** to see the flow request by request, work through `docs/FRAME_TRACES.md` alongside this file.
It has one row per request, showing every frame's contents after it (plus f, t, r and the hand),
hit or miss, the evicted key, and the reason. It is generated from the C engine (`python trace_tables.py`),
so it always matches the code. Try predicting each row before reading it.

---

## 1. Hash table (`hashtable.c`)

* **Hash function:** djb2, `hash = hash * 33 + c`, starting from 5381. Bucket = `hash % num_buckets`.
* **Collisions:** separate chaining. Each bucket holds a singly linked list of `HashNode {key, item, next}`.
  A new node is pushed onto the front of its chain.
* **Sizing:** each cache creates `2 × capacity` buckets, so the load factor is ≤ 0.5 and chains stay short.
* **`ht_remove`** keeps a `prev` pointer. Removing the head sets `buckets[b] = node->next`;
  otherwise `prev->next = node->next`. Then `free(node)`.
* **What it stores:** `item` is a `void *` pointing at the policy's own node (`LRUNode*`, `LFUEntry*`, `SCSlot*`).
  One hash table therefore serves all three policies.
* **Complexity:** O(1) average for get/put/remove, O(n) worst case (every key in one bucket; tested
  with 1 bucket).

## 2. LRU (`lru.c`): hash table + doubly linked list

```
head ⇄ [MRU] ⇄ … ⇄ [LRU] ⇄ tail        head and tail are dummy (sentinel) nodes
```
* `list_remove(node)`: `node->prev->next = node->next; node->next->prev = node->prev;`
* `list_push_front(node)`: link the node between `head` and `head->next` (4 pointer writes).
* **get:** hash lookup → if expired, remove and free → else unlink and push to the front.
* **put (new key, cache full):** the victim is `tail->prev`. Unlink it, remove it from the table,
  free its value and node, then insert the new node at the front.
* Sentinels mean `prev`/`next` are never NULL, so there are no special cases for the first or last node.

**Dry run** (capacity 3): `A B C A D`

| Request | Result | List (MRU → LRU) |
|---|---|---|
| A | miss | A |
| B | miss | B A |
| C | miss | C B A |
| A | hit, moved to front | A C B |
| D | miss, evict B (tail side) | D A C |

All operations are **O(1)** average. Space is O(capacity): each node holds 2 pointers plus key, value and expiry.

## 3. LFU (`lfu.c`): hash table + array with counters

* Each `LFUEntry` has `frequency` and `last_used`. `last_used` is a *logical clock* (`tick`) that
  increments on every access.
* **hit / update:** `frequency++`, `last_used = ++tick`. A new entry gets `frequency = 1`.
* **evict (`find_victim`):** a linear scan picks the lowest frequency. If frequencies are equal, the
  smaller `last_used` (less recently used) loses. The trace reports a tie when one occurs.
* We deliberately **do not** use O(1) frequency buckets, to keep the code simple.

**Dry run** (capacity 3): `A A A B C D`. After A×3: A f=3. B: f=1, t=4. C: f=1, t=5.
D arrives and the cache is full. B and C tie at f=1, B has the older t → **evict B**.

Complexity: get O(1) average. put is **O(capacity)**: a scan for the victim, or for a free slot.

### 3.1 Optional LFU aging (`maybe_age()` in `lfu.c`)

**Problem it solves.** Standard LFU never forgets. A key used 300 times during the first phase of a
workload keeps that count forever, so it stays cached long after it stops being used. New hot keys
(count 1, 2, 3, …) get evicted instead. This is called *cache pollution*. On the recency workload,
standard LFU managed only 11.8% hits while LRU got 97%.

**How it works.** `cache_set_lfu_aging(c, N)` stores N in every LFU structure the cache creates.
`lfu_get()` calls `maybe_age()` on every lookup. After N lookups it runs:
```c
for each slot in use:
    frequency = frequency / 2;
    if (frequency < 1) frequency = 1;     // never below 1
```
* Halving keeps the *relative* order (100 > 40 stays 50 > 20) while shrinking old leads geometrically.
* After k agings, a key that stopped being used has at most `old_count / 2^k` left.
* The minimum of 1 keeps the rule "a cached key has been used at least once".

**Dry run** (capacity 3, N = 4): `A A A B C D`

| Lookup | Request | Event | Frequencies after |
|---|---|---|---|
| 1–3 | A A A | miss, then 2 hits | A=3 |
| 4 | B | **aging runs first**: A 3 → 1; then B is a miss | A=1, B=1 |
| 5 | C | miss | A=1, B=1, C=1 |
| 6 | D | full; tie at frequency 1, A has the oldest `last_used` → **evict A** | B, C, D |

Standard LFU on the same sequence evicts B, because A's count of 3 protects it.

**Cost:** O(capacity) once every N lookups, which is O(capacity / N) amortised per lookup.
**Trade-off** (measured, BENCHMARK_REPORT §4.2):
- Large gains when popularity shifts: recency +65.4 points, changing +11.6.
- Small losses when popularity is stable: frequency −0.5, mixed −3.7.
- Frequent aging helps shifting workloads; rare aging helps stable ones.

## 4. Second Chance / Clock (`second_chance.c`)

* `slots[]` is a circular array, `hand` is the clock pointer, and each slot has a `ref_bit`.
* **hit:** `ref_bit = 1` (nothing moves).
* **insert:** use the first empty slot if there is one (the hand does not move). Otherwise run
  `clock_sweep`:
  ```
  while (1):
      slot = slots[hand]
      if slot.ref_bit == 1: slot.ref_bit = 0; hand = (hand + 1) % capacity   // second chance
      else: evict slot; hand = (hand + 1) % capacity; return slot
  ```
  The new entry starts with `ref_bit = 1`.
* If every bit is 1, one full lap clears them all, and the slot where the lap started is evicted.
  The loop always ends within capacity + 1 steps.

**Dry run** (capacity 3): `A B C D B E`

| Request | Action | Slots (key/ref) | Hand |
|---|---|---|---|
| A B C | fill empty slots | A/1 B/1 C/1 | 0 |
| D | clear 0, 1, 2, wrap, evict A at slot 0 | D/1 B/0 C/0 | 1 |
| B | hit → B ref = 1 | D/1 B/1 C/0 | 1 |
| E | slot 1 B: 1→0 (second chance); slot 2 C: ref 0 → evict | D/1 B/0 E/1 | 0 (wrapped) |

**Exact vs approximate LRU:** LRU keeps a full order and always evicts the true least-recent item.
Clock keeps only 1 bit: "used since the hand last passed?". It cannot tell *which* of several used
items is oldest, so it approximates LRU. In exchange it needs no pointer updates on a hit, which is
why operating systems use it for page frames. In the benchmarks its hit rate stayed within
about 1.5 points of LRU.

Complexity: get O(1). Eviction is O(capacity) worst case (one full lap), O(1) amortised in practice.

## 5. The Cache layer (`cache.c`): TTL, stats, dispatch

* `Cache` stores `policy` plus `void *instance` (the active LRU/LFU/SC structure). Each public
  function validates its input, then `switch (policy)` forwards to `lru_*`, `lfu_*` or `sc_*`.
* **TTL (lazy expiration):** `put` stores `expire_at = now + ttl` (0 = never). On `get`, if
  `now >= expire_at` the policy removes the entry and returns `RESULT_EXPIRED`. That counts as a
  miss *and* an expiration, which is separate from evictions. No background thread is used.
* `manual_time` lets the tests use a fake clock, so TTL behaviour is predictable.
* **Statistics:** hits, misses, evictions and expirations, plus an estimated structure size
  (`sizeof` × count, value strings excluded).
* **Trace:** each policy appends readable lines through `trace_add()`. The dashboard shows them.
  Benchmarks turn tracing off, which passes a NULL trace pointer.
* `cache_access(key)` = get, then put on a miss. This is one "request" in the simulator and the benchmarks.
* `cache_run_sequence` splits the key text first, then times **only** the access loop.

## 6. Adaptive engine (`adaptive.c`)

1. **Window:** a ring buffer of the last `window_size` keys (`window_next = (window_next+1) % size`).
2. Every `eval_interval` requests, the window is **replayed** in order into three *new, empty*
   caches (LRU, LFU, SC) of the same capacity with no TTL. Each replay gives a hit rate.
3. **Rule:** switch only if `best − current > threshold` (default 5 percentage points). Ties and small
   gains keep the current policy. This avoids constant flip-flopping. The decision is stored in `reason`.
4. **Migration (`cache_migrate`):** take a snapshot and order the entries *least valuable first*:
   * from LRU: tail → head
   * from LFU: by (frequency, last_used)
   * from SC: circular order starting at the hand

   Then re-insert them into the new structure. The most valuable entry goes in last, so it becomes
   the most recent. Values and `expire_at` are preserved, and already-expired entries are dropped.
   New metadata: LRU order = insertion order, LFU frequency = 1, SC ref = 1 with hand 0.
5. **Overhead:** each evaluation costs about 3 × window_count accesses plus allocations. The time is
   measured (`eval_seconds`) and shown in the benchmark. The engine is rule-based, not machine learning.

### 6.1 Dynamic evaluation schedule (optional)

The original (fixed) mode evaluates exactly every `eval_interval` requests. Each evaluation replays
the window three times, so on a workload that never changes, almost all of that work is wasted. The
dynamic mode (`cache_set_adaptive_dynamic(c, 1)`) changes *when* evaluations happen. *What* an
evaluation does is unchanged.

**State it keeps** (in `Cache`): `current_interval`, plus `period_hits` / `period_requests` (the live hit
rate since the last evaluation) and `reference_rate` (the live hit rate of the previous period).

**Rule 1: the interval grows while things are stable.**
```c
if (policy was kept)  current_interval = min(current_interval * 2, 8 * eval_interval);
```
*Why:* if the replay keeps choosing the same policy, the workload is probably stable, and checking
again soon would most likely give the same answer. Doubling (10 → 20 → 40 → 80) cuts the number of
evaluations from linear to logarithmic during a stable stretch. The cap of 8× bounds how stale a
decision can become.

**Rule 2: the interval drops back to the base after a change.**
```c
if (switched || early)  current_interval = eval_interval;
```
*Why:* right after a switch, or after a detected drop, the workload is clearly changing. The new
policy should be re-checked quickly, in case the change continues or the switch was wrong.

**Rule 3: an early evaluation when the live hit rate falls.** Checked on every request:
```c
live_rate = 100 * period_hits / period_requests;
if (period_requests >= eval_interval / 2 && live_rate < reference_rate - threshold)
    evaluate now (early = 1);
```
*Why:* a falling hit rate is the cheapest available signal that the access pattern has changed. It
costs one division per request, compared with three full replays. Waiting for at least half an
interval of data avoids reacting to noise. Comparing against the *previous period's* rate (not a
fixed target) means a workload with a naturally low hit rate does not keep triggering checks.

**Why the hit rate changes the interval at all:** the interval is a bet on how fast the workload is
changing.
- A steady hit rate suggests a stable workload, so the engine checks less often and saves overhead.
- A dropping hit rate is evidence of change, so it checks now and keeps checking often.

**Trace** (base 10, from `test_dynamic_adaptive`, key "SAME" × 200):
- Evaluations happen at requests 10, 30, 70 and 150 (gaps of 10, 20, 40 and 80, the cap), versus 20
  evaluations in fixed mode, with identical hits.
- The test then sends 20 new keys. The live rate falls from 100% to 94% (more than 5 points below the
  previous period), so an early evaluation runs and the interval resets to 10.

**Measured trade-off** (BENCHMARK_REPORT §4.1):
- Evaluations fell 66–86% and adaptive C time 1.8–2.9×.
- Hit rate is equal on stable workloads, but 0.65–3.7 points lower on shifting ones.
- The reason: a gradual shift may not drop the live rate by more than 5 points, so it is noticed only
  at the next (longer) scheduled check.
- Dynamic mode is therefore a speed-for-accuracy trade-off, not a free win, and fixed mode stays the default.

### 6.2 Data for the visualisations

* `EntryInfo.next_victim` is set by C **only when the cache is full**:
  * LRU: the node before `tail`;
  * LFU: the result of `find_victim()`;
  * Second Chance: `next_victim_slot()`, the first slot from the hand whose ref bit is 0, or the hand's
    own slot if every bit is 1. It changes nothing.
  * A C test checks over 3,000 random requests per policy that every predicted victim is the one evicted.
* `SwitchRecord.hits_before` lets the backend split the request stream into Gantt segments (policy,
  request range, live hit rate) for the policy timeline.

## 7. C ↔ Python (`cache_engine.py`)

* `ctypes.CDLL` loads the compiled DLL/.so. Each function's `argtypes`/`restype` is declared, so
  ctypes converts `bytes` ↔ `char*`, `int`, `double` and `void*` (the `Cache*` handle).
* `ctypes.Structure` classes mirror `EntryInfo`, `CacheStats` and `SwitchRecord` *field-for-field*.
  If the order or types differ, the data is read wrongly.
* `get` passes a 64 KB buffer that C fills with `strncpy`. Python decodes it.
* Python never allocates cache memory. C owns everything, and `close()` calls `cache_free`.

## 8. Memory management checklist

| Allocation | Freed by |
|---|---|
| `copy_string(value)` in every put | `remove_node` / `remove_entry` / `remove_slot`, clear, or replaced on update |
| `LRUNode` (calloc) | `remove_node`, `lru_clear` |
| `HashNode` (malloc in `ht_put`) | `ht_remove`, `ht_clear` |
| bucket array, entry/slot arrays, dummy nodes | `ht_free`, `lfu_free`, `sc_free`, `lru_free` |
| adaptive window, temporary replay caches, migration snapshot arrays | `cache_free`, `cache_free(simulated)`, `free(snapshot/ordered)` |

During migration, the old structure is freed **only after** the new one has copied every value,
because the snapshot still points into the old structure's memory.

### 8.1 How memory was checked

* `gcc -fanalyzer` (static, part of gcc) follows every path through each function, looking for leaks,
  double frees, use-after-free and NULL dereferences. It reported one issue: `lfu_put` could
  dereference a NULL `entry` if no free slot or victim was found. That cannot happen while the size
  counter is correct, but it is now guarded (`return -1`), and the same guard was added to `sc_put`.
* `core/memcheck.c` (dynamic) is compiled into the test build with `-include core/memcheck.h`, so every
  `malloc`/`calloc`/`free` goes through a wrapper. The wrapper stores a header (magic number and size)
  before each block and 8 guard bytes after it.
  * `free` reports a *double free* (magic = FREED), an *invalid free* (unknown magic) or an *overflow*
    (guard bytes changed).
  * At exit, allocations minus frees must equal 0.
  * Result: 166,276 allocations and 166,276 frees, 0 leaks, 0 errors.
* AddressSanitizer is not shipped with the installed MinGW gcc. `check_memory.sh` runs ASan/UBSan
  and Valgrind on Linux.

## 9. Complexity summary

| Policy | get | put (no eviction) | eviction | Extra space per entry |
|---|---|---|---|---|
| LRU | O(1) avg | O(1) avg | O(1) | 2 pointers |
| LFU | O(1) avg | O(capacity) (free-slot scan) | O(capacity) scan | 2 × 64-bit counters |
| Second Chance | O(1) avg | O(capacity) (free-slot scan) | O(capacity) worst case | 1 int (ref bit) |
| LFU aging pass | — | — | O(capacity) every N lookups | 2 ints per structure |
| Adaptive evaluation | — | — | O(window) per evaluation | window × 64 bytes |
| Dynamic schedule check | O(1) per request | — | — | 5 fields per cache |

Every structure is O(capacity) space, plus a hash table of 2 × capacity buckets.
