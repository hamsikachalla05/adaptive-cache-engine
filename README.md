# Adaptive Cache Management and Performance Optimization Engine

A caching engine written in **C**, wrapped for Python with **ctypes**, served by **Flask**, and explored
through a dark, tabbed dashboard (HTML/CSS/vanilla JS + Chart.js). The engine includes:
- three replacement policies: LRU, LFU and Second Chance (Clock);
- optional LFU frequency aging;
- TTL expiration;
- rule-based adaptive policy selection, with a fixed or dynamic evaluation schedule.

**Problem.** A cache has limited space. When it is full, a *replacement policy* decides what to throw
away. No single policy is best for every access pattern. This project:
1. implements three classic policies from scratch;
2. measures them on identical workloads;
3. adds a small rule-based engine that switches to whichever policy is performing best on recent traffic.

**Objectives.** Correct O(1)/O(n) data-structure implementations in C; a reusable library; measurable
results; a visual explanation of every policy, suitable for a live demonstration.

**Real-world uses.** Web/API response caching, database buffer pools, OS page replacement (Clock is
used for page frames), CDN edge caches, DNS resolvers.

## Architecture

```
 Browser dashboard (static/)          Other Python apps (examples/)
        │  fetch() JSON                       │ import
        ▼                                     ▼
   Flask backend (app.py) ──────────►  cache_engine.py  (thin ctypes wrapper)
                                              │  ctypes calls
                                              ▼
                         build/cache_engine.dll | libcache_engine.so
   ┌──────────────────────────────── core/ (C) ───────────────────────────────┐
   │ cache.c      public API, TTL, stats, trace, dispatch to active policy    │
   │ adaptive.c   request window, replay comparison, fixed/dynamic schedule,  │
   │              switching and migration                                     │
   │ lru.c        hash table + doubly linked list                             │
   │ lfu.c        hash table + entry array, frequency/last-used, opt. aging   │
   │ second_chance.c  hash table + circular array + reference bits + hand     │
   │ hashtable.c  djb2 hash, separate chaining                                │
   │ common.c     trace, timer, TTL check, string copies                      │
   └──────────────────────────────────────────────────────────────────────────┘
```

## Folder structure

```
core/                C library, test_cache.c (standalone tests), memcheck.c/.h (allocation checker)
cache_engine.py      Python wrapper (the reusable library interface)
app.py               Flask backend for the dashboard
workloads.py         benchmark request-sequence generators
benchmark.py         reproducible benchmark -> benchmark_results.json, docs/charts, docs/*.md/csv
static/              index.html, style.css, app.js (dashboard)
examples/            flask_api_cache_example.py (reuse in another Flask app)
tests/               test_python.py (wrapper + Flask endpoint tests)
build.bat/.sh        compile scripts           check_memory.bat/.sh   memory checks
docs/screenshots/    dashboard screenshots      report/                academic report (MD, DOCX, PDF)
CODE_EXPLANATION.md  data structures, algorithms, dry runs, complexity
VIVA_GUIDE.md        viva questions and a demo script
BENCHMARK_REPORT.md  methodology and measured results
```

## Build and run

Requirements: gcc (Windows: MSYS2 UCRT64 or MinGW-w64; Linux: gcc), Python 3.9+, Flask
(plus matplotlib, only for `benchmark.py` charts).

**Windows (PowerShell)**
```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
```
```powershell
.\build.bat
```
```powershell
.\build\test_cache.exe
```
```powershell
.\check_memory.bat
```
```powershell
python app.py
```

**Linux**
```
sh build.sh && ./build/test_cache && sh check_memory.sh
pip install flask && python3 app.py
```

Open http://127.0.0.1:5000. Add `?demo=lru`, `lfu`, `sc`, `adaptive`, `bench` or `api` to the URL to
replay a fixed scenario. Python tests: `python -m unittest discover tests -v`.
Chart.js is loaded from a CDN, so charts need internet access; everything else works offline.

## Optimizations (each one optional, with the original kept as a baseline)

* **LFU frequency aging:** `cache_set_lfu_aging(c, N)` halves every frequency (minimum 1) every N
  lookups, so keys that were popular long ago can be evicted. 0 = standard LFU.
* **Dynamic adaptive evaluation:** `cache_set_adaptive_dynamic(c, 1)`. When an evaluation keeps the
  current policy, the next one waits twice as long (up to 8 × the base interval). After a switch, or
  when the live hit rate falls more than the threshold below the previous period, it goes back to the
  base interval. The default is the original fixed interval.

**Measured effect** (mean of 3 seeds; full details in `BENCHMARK_REPORT.md`):
- **Dynamic adaptive:**
  - Evaluations fell 66–86%.
  - Adaptive C time per request fell 1.8–2.9×.
  - Hit rate was unchanged on stable workloads but 0.65–3.7 points lower on shifting ones.
  - It trades accuracy for overhead; it is not a pure gain.
- **LFU aging** (every 500 lookups):
  - +65.4 points on recency and +11.6 on changing workloads.
  - −0.5 on frequency and −3.7 on mixed workloads.

## Memory checking

The installed MinGW gcc ships no AddressSanitizer runtime, so `check_memory.bat` uses two tools that
need no extra installs:
1. `gcc -fanalyzer`: static analysis for leaks, double frees, use-after-free and NULL dereferences. It
   found one possible NULL dereference in `lfu_put`, which is now guarded.
2. `core/memcheck.c`, which wraps malloc/calloc/free in the test build. It counts every allocation,
   detects double or invalid frees, and checks guard bytes for overflows.

Latest result: 122 checks passed, 166,276 allocations, 166,276 frees, 0 leaks, 0 errors.
On Linux, `check_memory.sh` also runs AddressSanitizer/UBSan, and Valgrind if it is installed.

## Library interface

C (`core/cache.h`):

| Function | Purpose |
|---|---|
| `cache_create(policy, capacity, ttl)` | `POLICY_LRU / LFU / SECOND_CHANCE / ADAPTIVE`; ttl 0 = off |
| `cache_get(c, key, out, size)` | `RESULT_HIT / MISS / EXPIRED`, -1 on bad input |
| `cache_put(c, key, value)` | 1 if something was evicted, 0 if not, -1 on error |
| `cache_delete`, `cache_reset`, `cache_free` | remove one key / empty + zero stats / release memory |
| `cache_get_stats`, `cache_snapshot` | counters / current structure, including the next eviction candidate |
| `cache_configure_adaptive(c, window, interval, threshold)` | adaptive settings |
| `cache_set_adaptive_dynamic(c, on)`, `cache_set_lfu_aging(c, n)` | optional optimizations |

Python:
```python
from cache_engine import Cache
cache = Cache("lfu", capacity=100, ttl=30, lfu_aging=1000)   # "lru" | "lfu" | "second_chance" | "adaptive"
cache.put("user:1", '{"name": "Asha"}')
cache.get("user:1")        # value, or None on miss/expired
cache.stats()              # hits, misses, evictions, expirations, hit_rate, policy, ...

auto = Cache("adaptive", capacity=100)
auto.configure_adaptive(window_size=500, interval=500, threshold=5.0, dynamic=True)
```
See `examples/flask_api_cache_example.py` for caching API responses in another Flask app.

## Dashboard

Every visual is drawn from C engine output (snapshots, traces, statistics, switch history). No policy
logic runs in JavaScript. Colours are fixed throughout:
- **Status:** green = hit, red = miss, amber = eviction, pink = expiration.
- **Policy:** blue = LRU, orange = LFU, cyan = Second Chance, violet = adaptive.

* **Simulator:**
  * LRU: a linked list with next/prev arrows, MRU/LRU tags, animated moves and a ghost of the evicted node.
  * LFU: frequency bars, with the next victim marked by C.
  * Second Chance: a clock with ref-bit dots and a moving hand.
  * All policies: hash buckets with collisions highlighted, and the C engine's step-by-step trace.
  * Adaptive mode: the active policy, replay hit rates and a Gantt-style policy timeline whose tooltips
    show the request range, live hit rate and reason.
* **Benchmark:** six modes on one sequence, shown as:
  * metric cards;
  * hit-rate, time and eviction bar charts;
  * a hit rate over time line chart;
  * fixed vs dynamic policy timelines;
  * original-vs-optimized tables;
  * CSV export.
* **API Caching Demo:** a local function with an **artificial, configurable delay** stands in for an
  expensive backend. It compares cached and uncached response time; TTL expiry shows as EXPIRED.

| Simulator: LRU | Simulator: Second Chance |
|---|---|
| ![LRU](docs/screenshots/sim_lru.png) | ![Second Chance](docs/screenshots/sim_second_chance.png) |
| **Simulator: LFU** | **Simulator: adaptive (dynamic) with policy timeline** |
| ![LFU](docs/screenshots/sim_lfu.png) | ![Adaptive](docs/screenshots/sim_adaptive.png) |

![Benchmark](docs/screenshots/benchmark.png)
![API demo](docs/screenshots/api_demo.png)

## Hit rate summary (mean of 3 seeds, capacity 50, 50,000 requests)

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | **97.0** | 11.8 | 77.2 | 96.6 | **97.0** | **97.0** |
| frequency | 53.6 | **62.5** | 62.0 | 52.1 | 57.5 | 56.8 |
| uniform | 10.1 | 10.0 | 10.1 | 10.1 | 10.1 | 10.1 |
| sequential | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 |
| mixed | 31.1 | **43.3** | 39.6 | 29.7 | 40.5 | 36.9 |
| changing | **59.4** | 39.4 | 51.0 | 58.3 | 59.1 | 56.0 |

Neither adaptive mode beat the best single policy on average. Their value is getting close to it without
knowing the workload in advance.

## Known limitations

* Single-threaded; the C cache is not thread-safe (Flask runs with `threaded=False`).
* LFU eviction is an O(capacity) linear scan. Aging helps with stale counts, but the best interval
  depends on the workload.
* The dynamic adaptive schedule reacts later to gradual shifts, which costs some hit rate (see above).
* Expiration is lazy: expired entries are removed only when accessed or evicted.
* Keys: 1–63 characters, no whitespace. The Python wrapper returns values up to 64 KB.
* Memory figures are estimates from `sizeof()` of the structures (value strings excluded),
  not measured process memory.
* Migration resets policy metadata (LFU counts restart at 1, reference bits at 1).
* AddressSanitizer is not available with the installed Windows gcc; the Windows memory check is static
  analysis plus the custom allocation checker.
