# Benchmark Report

All numbers below were produced by `python benchmark.py` on the development machine
(Windows 11, Intel Core Ultra 7 155H, 16 GB RAM, gcc 16.1 `-O2`, Python 3.14). Raw data:
`benchmark_results.json`, `docs/benchmark_summary.csv`; tables: `docs/benchmark_tables.md`.
Timings differ between machines and runs; hit rates and counts are deterministic for a given seed.

## 1. Methodology

* **Identical input:** for each workload and seed, one key sequence is generated and fed to all six
  modes: LRU, LFU, LFU + aging, Second Chance, Adaptive (fixed interval) and Adaptive (dynamic interval).
* **Identical conditions:** every run starts from a new, empty cache with capacity 50, no TTL, and the
  same adaptive settings (window = base interval = 500 requests, threshold 5 points). LFU aging runs
  every 500 lookups (10 × capacity).
* **What is timed:** only the C access loop (`cache_run_sequence`: get, plus put on a miss), measured
  with `QueryPerformanceCounter`. Parsing the key text and Python overhead are excluded. The sequence
  is fed in 25 chunks so hit rate over time can be recorded; the 25 chunk times are summed.
* **Repetition:** each configuration is run 5 times and the median time is reported. Results are then
  averaged over 3 seeds (42, 7, 2026). 50,000 requests per run, from a 500-key universe.
* **Memory:** *estimated* data-structure bytes from `sizeof()` × element counts (value strings
  excluded). This is not measured process memory.
* **Adaptive overhead:** time spent inside evaluation (three replays plus any migration), measured
  separately in C (`eval_seconds`).

## 2. Workloads (`workloads.py`)

| Workload | Definition | Favours |
|---|---|---|
| recency | a sliding working set of 50 keys that drifts across the key space | recency (LRU, SC) |
| frequency | Zipf-like popularity (weight 1/rank), stable over time | frequency (LFU) |
| uniform | every key equally likely | nobody (hit rate ≈ capacity/keys) |
| sequential | loop over all 500 keys in order | nobody: every policy gets 0% when the loop is bigger than the cache |
| mixed | 70% Zipf keys plus 30% one-time scan keys | LFU (scan resistance) |
| changing | 1/3 frequency, then 1/3 mixed, then 1/3 recency | adaptive policies |

## 3. Results (mean of 3 seeds)

### Hit rate (%)

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | **97.00** | 11.81 | 77.19 | 96.55 | **97.00** | **97.00** |
| frequency | 53.59 | **62.45** | 61.96 | 52.05 | 57.47 | 56.82 |
| uniform | 10.13 | 9.97 | 10.05 | 10.12 | 10.13 | 10.13 |
| sequential | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 |
| mixed | 31.08 | **43.34** | 39.64 | 29.66 | 40.53 | 36.86 |
| changing | **59.39** | 39.36 | 50.99 | 58.25 | 59.10 | 56.01 |

![Hit rate by workload](docs/charts/hit_rate.png)

### C execution time (ns per request)

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | 86.9 | 504.0 | 202.6 | 93.4 | 488.7 | 171.6 |
| frequency | 300.6 | 283.6 | 317.2 | 286.6 | 1355.4 | 609.9 |
| uniform | 462.6 | 516.3 | 626.1 | 447.7 | 1966.0 | 744.9 |
| sequential | 489.1 | 546.8 | 555.5 | 449.0 | 1957.6 | 709.9 |
| mixed | 428.3 | 389.7 | 466.3 | 401.2 | 1781.2 | 752.9 |
| changing | 277.6 | 372.4 | 368.8 | 271.1 | 1267.5 | 709.6 |

![Execution time](docs/charts/time.png)

A miss costs much more than a hit, because it allocates a value string and a hash node (and
frees the victim's). Time per request therefore tracks the *miss rate* more than the policy:
LRU on the recency workload is cheapest (87 ns at a 97% hit rate). LFU's O(capacity) eviction
scan shows on miss-heavy workloads.

### Estimated structure memory (bytes, full cache of 50, values excluded)

| LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|
| 17,544 | 17,768 | 17,768 | 16,952 | 49,544 | 49,544 |

Second Chance is the smallest (one `int` reference bit per slot, no list pointers). Adaptive mode adds
the 500-key request window (500 × 64 bytes = 32,000 bytes). Aging adds two `int` fields per
LFU structure, not per entry.

## 4. Original vs optimized

| Workload | LFU | LFU + aging | Δ hit | Fixed | Dynamic | Δ hit | Evals fixed → dynamic (early) | Eval ms fixed → dynamic | Switches fixed / dynamic |
|---|---|---|---|---|---|---|---|---|---|
| recency | 11.81 | 77.19 | **+65.38** | 97.00 | 97.00 | 0.00 | 100 → 14 (0) | 18.9 → 3.2 | 0 / 0 |
| frequency | 62.45 | 61.96 | −0.49 | 57.47 | 56.82 | −0.65 | 100 → 27 (5) | 51.3 → 14.2 | 1 / 0.67 |
| uniform | 9.97 | 10.05 | +0.08 | 10.13 | 10.13 | 0.00 | 100 → 14 (0) | 78.2 → 11.0 | 0 / 0 |
| sequential | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | 100 → 14 (0) | 72.7 → 9.6 | 0 / 0 |
| mixed | 43.34 | 39.64 | **−3.70** | 40.53 | 36.86 | **−3.67** | 100 → 23 (2.7) | 66.6 → 15.1 | 1 / 0.67 |
| changing | 39.36 | 50.99 | **+11.63** | 59.10 | 56.01 | **−3.09** | 100 → 34 (10) | 47.4 → 17.3 | 2 / 2 |

(Fractional values are means over the 3 seeds.)

![Adaptive evaluation overhead](docs/charts/eval_overhead.png)

### 4.1 Dynamic adaptive evaluation: what improved and what did not

* **Overhead, improved on every workload.** Evaluations fell from 100 to 14–34 (−66% to −86%). Time
  spent evaluating fell by 63–87%. Total adaptive C time per request fell by **1.8×–2.9×** (for
  example 1966 → 745 ns on uniform, 1268 → 710 ns on changing).
* **Hit rate, not improved on average.** Stable workloads (recency, uniform, sequential) are unchanged.
  On workloads that shift or mix, the dynamic schedule averaged 0.65–3.7 points *lower*:
  * Once the policy has been stable it waits up to 8 × 500 = 4,000 requests between checks.
  * A shift that lowers the hit rate only gradually never trips the early check
    (live rate more than 5 points below the previous period).
  * So the switch happens later, or, for one of the three mixed/frequency seeds, not at all.
* **Seed-dependent.** On seed 42 of the changing workload the dynamic mode was *better*: 61.25% vs
  58.00%, because it skipped an LFU → Second Chance switch that hurt the fixed mode. The base-interval
  sweep shows the same mixed picture:

| Base interval (changing, seed 42) | Fixed hit % | Dynamic hit % | Fixed evals | Dynamic evals | Fixed eval ms | Dynamic eval ms |
|---|---|---|---|---|---|---|
| 100 | 59.18 | 59.18 | 500 | 203 | 52.6 | 26.4 |
| 250 | 59.18 | 59.18 | 200 | 67 | 58.3 | 17.8 |
| 500 | 58.00 | 61.25 | 100 | 28 | 51.1 | 15.5 |
| 1000 | 64.91 | 63.29 | 50 | 15 | 44.9 | 14.0 |

**Conclusion:** the dynamic schedule is a clear win for *overhead* (2–3× faster adaptive mode). It
trades a small, workload-dependent loss in hit rate (up to about 3.7 points in our tests) for that
speed. It is not a free improvement, and the fixed mode remains available as the baseline.

### 4.2 LFU aging: what improved and what did not

* **Large gains when popularity changes over time:** recency +65.4 points, changing +11.6 points.
  Standard LFU keeps the high counts of keys that are no longer used, so it evicts the new hot keys
  instead (cache pollution). Halving the counts lets stale keys fall back.
* **Small losses when popularity is stable:** frequency −0.5, mixed −3.7 points. Aging also erodes the
  lead that genuinely popular keys had built over one-time scan keys.
* **The interval matters (seed 42):**

| Workload | off | 100 | 250 | 500 | 1000 | 2500 | 5000 |
|---|---|---|---|---|---|---|---|
| recency | 11.86 | 96.92 | 92.41 | 77.21 | 53.75 | 27.37 | 16.08 |
| frequency | 62.17 | 54.46 | 58.23 | 61.65 | **64.76** | 64.34 | 63.77 |
| mixed | 43.74 | 32.36 | 36.09 | 39.46 | 43.13 | **44.54** | 44.01 |
| changing | 39.08 | **59.97** | 56.78 | 50.76 | 46.31 | 41.11 | 39.82 |

![LFU aging sensitivity](docs/charts/aging_sensitivity.png)

  Frequent aging helps shifting workloads and hurts stable ones. Moderate aging (1000–2500) slightly
  *beats* standard LFU even on the frequency and mixed workloads. No single interval is best everywhere.
* **Cost:** each aging pass is an O(capacity) loop. Time per request was similar or lower on
  hit-heavy runs (fewer misses), and up to about 20% higher on miss-heavy runs.

## 5. Trade-offs

| | Hit rate | Speed | Memory |
|---|---|---|---|
| LRU | best on recency and changing | O(1); fastest at high hit rates | 2 pointers per entry |
| LFU | best on stable popularity and scans | O(capacity) eviction scan | 2 counters per entry |
| LFU + aging | fixes LFU on shifting popularity, small loss on stable | plus an O(capacity) pass every N lookups | same as LFU |
| Second Chance | within about 1.5 points of LRU | as fast as LRU or faster, no list updates on a hit | smallest (1 bit/int per slot) |
| Adaptive (fixed) | close to the best policy without prior knowledge | about 4× slower (replays) | plus the window |
| Adaptive (dynamic) | slightly lower on shifting workloads | about 2× slower than fixed policies, 2–3× faster than fixed adaptive | plus the window |

## 6. Observations and limitations

* No adaptive mode beat the best *single* policy for a given workload on average. Their value is getting
  close to it without knowing the workload in advance. The changing workload, interval 1000, seed 42,
  is the exception: adaptive (fixed) reached 64.9% vs LRU's 59.4%.
* Sequential scans larger than the cache give 0% for every policy. Handling that needs scan-resistant
  designs (for example ARC or LIRS), which are out of scope.
* Results come from synthetic workloads and a single-threaded loop. Real traces, multithreading and
  CPU-cache effects were not studied.
* Timings vary by a few percent between runs. They are medians of 5 repetitions, not formal
  confidence intervals.
