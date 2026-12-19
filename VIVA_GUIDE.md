# Viva Guide

## Hashing and pointers
1. **Why a hash table?** It finds a key's node in O(1) average time. Without it, LRU would have to scan the list (O(n)).
2. **Which hash function?** djb2: `hash = hash*33 + c`, starting at 5381. It is simple and spreads short strings well.
3. **How are collisions handled?** Separate chaining: keys that share a bucket are kept in a linked list.
4. **Why 2 × capacity buckets?** The load factor stays ≤ 0.5, so chains stay short.
5. **Worst case of the hash table?** O(n), when all keys collide. The test uses 1 bucket to force this.
6. **Why does the hash table store `void *`?** One implementation then serves all three policies, each storing its own node type.
7. **How do you delete from a chain?** Track `prev`. If removing the head, update `buckets[b]`; otherwise `prev->next = node->next`. Then free the node.

## Linked lists and LRU
8. **Why doubly linked?** To unlink a node in O(1) you need its predecessor. `prev` gives it directly.
9. **What are the dummy head/tail nodes for?** Every real node always has non-NULL neighbours, so insert and remove have no edge cases.
10. **Where is the MRU and where is the LRU?** MRU is `head->next`; LRU is `tail->prev`.
11. **What happens on a hit?** `list_remove(node)`, then `list_push_front(node)`.
12. **LRU complexity?** O(1) average for get, put and evict. Space is O(capacity).
13. **When is LRU bad?** On a loop or scan bigger than the cache: the sequential workload gave 0% hits.

## LFU
14. **How is frequency tracked?** A counter per entry, incremented on every hit or update. New entries start at 1.
15. **How are ties broken?** By `last_used`, a logical clock: the least recently used entry among the tied ones is evicted.
16. **Why a linear scan?** It is simple and correct. Eviction is O(capacity). O(1) frequency-bucket LFU exists but is more complex.
17. **Why did LFU score only 11.9% on the recency workload?** Old keys keep high counts after they stop being used (no aging), so new hot keys get evicted.
18. **When is LFU best?** With stable popularity (Zipf-like). It reached 62.2% vs LRU's 53.4% on the frequency workload.

## Second Chance / Clock and circular queues
19. **What is the reference bit?** A flag set to 1 on every access, meaning "used recently".
20. **Describe the clock sweep.** At the hand: if ref = 1, clear it and advance; if ref = 0, evict and insert there. The hand always moves `(hand+1) % capacity`.
21. **What if every bit is 1?** One full lap clears them all, and the slot where the lap started is evicted (tested).
22. **How does it approximate LRU?** Recently used entries survive one pass of the hand. It only knows "used since the last pass", not the exact order.
23. **Why use it instead of exact LRU?** A hit only sets a bit, with no pointer changes. That is cheap in hardware and OS page tables. It reached 96.5% vs LRU's 96.9% on the recency workload.
24. **What value does a new entry's ref bit get?** 1, so a new entry is not evicted at the very next sweep.
25. **How are empty slots handled?** They are filled first; the hand only runs when the cache is full.

## TTL
26. **What is lazy expiration?** The expiry is checked only when a key is accessed. There is no background thread.
27. **Expiration vs eviction?** An expiration happens because time ran out. An eviction happens because space ran out. They are counted separately.
28. **How is TTL tested deterministically?** With `cache_set_manual_time` (a fake clock).

## Adaptive selection
29. **How does it choose a policy?** It replays the last *window* keys into fresh LRU, LFU and SC caches and compares their hit rates.
30. **Why fresh caches?** All three get identical starting conditions (empty) and the identical sequence, so the comparison is fair.
31. **Why a threshold?** To avoid switching back and forth when results are almost equal. A switch only happens if the gain is greater than 5 points (configurable).
32. **How is data migrated?** Entries are re-inserted least valuable first, so the most valuable becomes the most recent. Values and expiry times are kept. Metadata is reset (LFU count 1, ref bit 1).
33. **Does adaptive always win?** No. In our runs it was never better than the best fixed policy. It tracks the best policy without knowing the workload, and costs about 4× C time.
34. **Is it machine learning?** No. It is a deterministic rule: measure, compare, then switch if the gain is above the threshold.

## Complexity, memory, benchmarking
35. **How do you avoid memory leaks?** Every malloc has a matching free (see CODE_EXPLANATION §8). The tests run 2000 create/fill/free rounds and check that the hash-table count equals the cache size.
36. **Why free the old structure only after migration?** The snapshot's value pointers point into it.
37. **How is time measured?** `QueryPerformanceCounter` / `clock_gettime` around the C loop only, taking the median of repeated runs.
38. **Algorithm time vs API latency?** The benchmark measures C nanoseconds per request. The API demo measures the whole Flask handler, including the artificial delay.
39. **Is the memory figure real?** It is an estimate: `sizeof` of the structures × count, excluding value strings. It is not measured process RSS.
40. **Why is the C time per request lower on the recency workload?** Hits avoid malloc/free for the new value and the hash node, so a high hit rate means less work.

## C ↔ Python and design
41. **How does Python call C?** ctypes loads the shared library, and `argtypes`/`restype` describe each signature.
42. **What if a `ctypes.Structure` doesn't match the C struct?** The fields would be read from the wrong offsets, giving garbage. They must match exactly.
43. **Why C for the core?** Explicit memory control, pointers and speed, and it demonstrates the data structures directly.
44. **Why is the app single-threaded?** The C cache has no locks. Concurrency was out of scope.
45. **Practical uses?** API response caching (see the example app), DB buffer pools, OS page replacement, CDN/DNS caches.
46. **Limitations?** LFU has no aging, eviction scans are O(n), expiry is lazy, keys are limited to 63 characters, and there is no thread safety.

## Optimizations added after the first version
47. **What problem does LFU aging solve?** Cache pollution: old high counts keep stale keys cached forever. Halving all counts every N lookups lets them fade (recency workload: 11.8% → 77.2%).
48. **Why halve instead of resetting to 1?** Halving keeps the relative order of popular keys but shrinks old leads geometrically. Resetting would throw away all frequency information and make LFU behave like FIFO with LRU tie-breaks.
49. **Why a minimum of 1?** A cached key has been used at least once, and count 0 would make freshly aged keys look unused.
50. **Does aging always help?** No. It cost 3.7 points on the mixed workload and 0.5 on frequency. The best interval depends on how fast popularity changes; at 1000–2500, LFU beat standard LFU even on stable workloads.
51. **Cost of aging?** An O(capacity) loop every N lookups, so O(capacity/N) amortised. No extra memory per entry.
52. **What does the dynamic adaptive mode change?** Only *when* evaluations run, not how. The interval doubles every time the policy is kept (up to 8× the base) and resets to the base after a switch or an early check.
53. **Why does the interval grow when the policy stays the same?** Repeated "keep" decisions suggest a stable workload, so checking soon would very likely give the same answer. Doubling turns a long stable stretch's evaluation count from linear to logarithmic.
54. **Why does it shrink after a switch?** The workload just changed, so the new choice should be confirmed quickly in case the change continues or the switch was wrong.
55. **What triggers an early evaluation?** The live hit rate since the last evaluation falls more than `threshold` points below the previous period's rate, after at least half an interval of requests.
56. **Why compare with the previous period and not a fixed target?** Workloads have very different natural hit rates (10% uniform, 97% recency). A relative drop detects *change* in any of them.
57. **Measured result?** 66–86% fewer evaluations and 1.8–2.9× less adaptive C time. But hit rate was 0.65–3.7 points lower on shifting workloads, because gradual shifts are detected later. It is a trade-off, not a free improvement.
58. **How did you check memory without AddressSanitizer?** With `gcc -fanalyzer` (static path analysis) plus my own malloc/free wrapper in the test build, which counts allocations, detects double or invalid frees and checks guard bytes. Result: 166,276 allocations and frees, 0 leaks, 0 errors.
59. **Did the analyzer find anything?** One possible NULL dereference in `lfu_put` if no slot were found. It is unreachable while the size counter is correct, but now guarded.
60. **How does the dashboard know the next victim without re-implementing the policy?** C sets `next_victim` in each snapshot (LRU tail, LFU `find_victim`, clock's first ref-0 slot from the hand). A test confirms the prediction matches the actual eviction on 3,000 random requests per policy.
61. **Where does the Gantt timeline come from?** C records each switch's request number, replay rates and hit count. The backend turns these into segments: policy, request range, live hit rate and reason.

62. **How can you show the frame contents after every request, like an OS page-replacement table?** With `docs/FRAME_TRACES.md`, generated by `trace_tables.py` from the C engine, or with the live Step history table in the simulator. Both read the C snapshot after each request, so they always match the code.
63. **What are the hit counts for the textbook string `7 0 1 2 0 3 0 4 2 3 0 3 2` with 3 frames?** LRU: 4 hits, 9 misses. LFU: 5 hits, 8 misses. Second Chance: 4 hits, 9 misses. The full row-by-row tables are in `docs/FRAME_TRACES.md`.

## Five-minute demo script
1. **(30 s)** Problem: a full cache must choose what to evict, and the best policy depends on the access pattern. Show the architecture diagram in the README.
2. **(90 s) Simulator:**
   * LRU, capacity 3, play `A B C A D`: A slides to the head, the dashed amber node is the next victim, and B appears as an "EVICTED" ghost.
   * Switch to Second Chance and step `A B C D B E`: the hand sweeps, ref-bit dots turn grey, and B survives with a second chance.
   * Point at the colour legend and the C trace lines.
   * Scroll to **Step history**: each row shows the frames after that request, which is the same table
     as in `docs/FRAME_TRACES.md` and the one examiners expect for page-replacement questions.
   * Pacing: use **Step** while talking, or **Play** with the default 2.5 s pause. Slow it to 4–5 s on a
     projector, or speed it up if time is short.
3. **(60 s)** Choose Adaptive (dynamic), capacity 2, window/interval 12, and play the sequence `H H X1 X2 H X3 X4 H X5 X6 H X7`.
   * At request 12 it switches LRU → LFU.
   * Show the replay hit-rate bars, the reason, and the Gantt timeline (hover a segment for range, hit rate and reason).
   * "Next check in 12 requests" shows the dynamic schedule.
4. **(60 s) Benchmark:**
   * Run Changing. Show the hit-rate-over-time line chart (the policies cross as the phases change) and the fixed-vs-dynamic timelines.
   * Point at the metric card: dynamic cuts evaluation overhead by about 70–80%.
   * Run Recency-heavy: LFU collapses and LFU + aging recovers most of the gap.
   * Export CSV.
5. **(45 s) API demo:** TTL 5 s, 300 ms delay.
   * Send a batch: misses take about 300 ms and hits are sub-millisecond, as the cached-vs-uncached bars show.
   * Wait 5 s and send again: a pink EXPIRED bar.
6. **(15 s)** Close:
   * `build\test_cache.exe` gives 122 checks, 0 failures.
   * `check_memory.bat` gives no analyzer warnings, 0 leaks and 0 errors.
   * The library is reusable (`examples/`).
   * Tip: `http://127.0.0.1:5000/?demo=sc` (or `lru`, `lfu`, `adaptive`, `bench`, `api`) replays a scenario instantly if time is short.
