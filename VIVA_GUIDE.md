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

## Five-minute demo script
1. **(30 s)** Problem: a full cache must choose what to evict, and the best policy depends on the access pattern. Show the architecture diagram in the README.
2. **(90 s) Simulator:**
   * LRU, capacity 3, play `A B C A D`: A moves to the head, B is evicted from the tail.
   * Switch to Second Chance and step `A B C D B E`: point at the reference bits, the clock hand sweep and the second chance B gets.
   * Read the C trace lines aloud.
3. **(60 s)** Adaptive, capacity 2, window/interval 12. Paste `H H X1 X2 H X3 X4 H X5 X6 H X7` and play. After the 12th request it switches LRU → LFU. Show the replay hit rates and the reason.
4. **(60 s) Benchmark:**
   * Run Recency-heavy: LRU/SC win and LFU collapses.
   * Run Mixed: LFU wins and Adaptive ends on LFU.
   * Point at the eval overhead column, then export CSV.
5. **(45 s) API demo:** TTL 5 s, 300 ms delay. Send a batch: the first request is a ~300 ms miss, repeats are sub-millisecond hits. Wait 5 s and send again: a MISS caused by expiry.
6. **(15 s)** Close: `./build/test_cache` shows 107 checks with 0 failures, and the library is reusable (`examples/`).
