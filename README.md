# Adaptive Cache Management and Performance Optimization Engine

A caching engine written in **C** (LRU, LFU, Second Chance/Clock, TTL and rule-based adaptive
policy selection), wrapped for Python with **ctypes**, served by **Flask**, and explored through a
single tabbed dashboard (HTML/CSS/vanilla JS + Chart.js).

**Problem.** A cache has limited space. When it is full, a *replacement policy* decides what to throw
away. No single policy is best for every access pattern. This project implements three classic policies
from scratch, measures them on identical workloads, and adds a small rule-based engine that switches
to whichever policy is performing best on recent traffic.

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
   │ adaptive.c   request window, replay comparison, switching, migration     │
   │ lru.c        hash table + doubly linked list                             │
   │ lfu.c        hash table + entry array with frequency / last-used         │
   │ second_chance.c  hash table + circular array + reference bits + hand     │
   │ hashtable.c  djb2 hash, separate chaining                                │
   │ common.c     trace, timer, TTL check, string copies                      │
   └──────────────────────────────────────────────────────────────────────────┘
```

## Folder structure

```
core/              C library + test_cache.c (standalone C tests)
cache_engine.py    Python wrapper (the reusable library interface)
app.py             Flask backend for the dashboard
workloads.py       benchmark request-sequence generators
static/            index.html, style.css, app.js (dashboard)
examples/          flask_api_cache_example.py (reuse in another Flask app)
tests/             test_python.py (wrapper + Flask endpoint tests)
build.bat/build.sh compile scripts
CODE_EXPLANATION.md   data structures, algorithms, dry runs, complexity
VIVA_GUIDE.md         viva questions and a demo script
```

## Build and run

Requirements: gcc (Windows: MSYS2 UCRT64 or MinGW-w64; Linux: gcc), Python 3.9+, Flask.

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
pip install flask
```
```powershell
python app.py
```

**Linux**
```
sh build.sh && ./build/test_cache
pip install flask && python3 app.py
```

Open http://127.0.0.1:5000. Python tests: `python -m unittest discover tests -v`.
Chart.js is loaded from a CDN, so charts need internet access (everything else works offline).

## Library interface

C (`core/cache.h`):

| Function | Purpose |
|---|---|
| `cache_create(policy, capacity, ttl)` | `POLICY_LRU / LFU / SECOND_CHANCE / ADAPTIVE`; ttl 0 = off |
| `cache_get(c, key, out, size)` | `RESULT_HIT / MISS / EXPIRED`, -1 on bad input |
| `cache_put(c, key, value)` | 1 if something was evicted, 0 if not, -1 on error |
| `cache_delete`, `cache_reset`, `cache_free` | remove one key / empty + zero stats / release memory |
| `cache_get_stats`, `cache_snapshot` | counters / current structure (for visualisation) |
| `cache_configure_adaptive(c, window, interval, threshold)` | adaptive settings |

Python:
```python
from cache_engine import Cache
cache = Cache("adaptive", capacity=100, ttl=30)   # "lru" | "lfu" | "second_chance" | "adaptive"
cache.put("user:1", '{"name": "Asha"}')
cache.get("user:1")        # value, or None on miss/expired
cache.stats()              # hits, misses, evictions, expirations, hit_rate, policy, ...
```
See `examples/flask_api_cache_example.py` for caching API responses in another Flask app.

## Dashboard

* **Simulator** – choose a policy and capacity, send keys or play a sequence step by step. The
  view is drawn only from the C engine's snapshot: LRU linked list (MRU→LRU), LFU slots with
  frequency/last-use, Second Chance circle with reference bits and an animated clock hand, hash
  buckets (collisions highlighted), and the C engine's own explanation of each operation. Adaptive
  mode also shows replay hit rates, the reason for the decision and the switch timeline.
* **Benchmark** – runs one generated (or custom) sequence through all four modes; hit rate,
  C execution time, evictions, estimated memory, adaptive overhead, switch timeline, CSV export.
* **API Caching Demo** – a local function with an **artificial, configurable delay** stands in for an
  expensive backend; compare cached vs uncached latency and watch TTL expiry turn hits into misses.

Screenshots: *[placeholder – add screenshots of the three tabs here]*

## Sample measured results

50,000 requests, 500 unique keys, capacity 50, seed 42, median of 5 runs, adaptive interval/window 500,
threshold 5 pts. Measured on the development machine (Windows 11, gcc 16.1 -O2); timings vary by machine.

| Workload | LRU | LFU | Second Chance | Adaptive (final policy) |
|---|---|---|---|---|
| Recency-heavy | **96.9%** | 11.9% | 96.5% | 96.9% (LRU) |
| Frequency-heavy | 53.4% | **62.2%** | 51.8% | 55.2% (LFU) |
| Uniform | 10.2% | 10.0% | 10.1% | 10.2% (LRU) |
| Sequential scan | 0.0% | 0.0% | 0.0% | 0.0% (LRU) |
| Mixed | 30.9% | **43.7%** | 29.5% | 39.9% (LFU) |
| Changing | **59.2%** | 39.1% | 58.1% | 58.0% (Second Chance) |

Adaptive never beat the best fixed policy here; it lands close to the best one without knowing the
workload in advance, at a cost of roughly 4× C execution time (e.g. 52 ms of 73 ms total was
evaluation on the frequency workload). Raw numbers: `benchmark_results.json`.

## Known limitations

* Single-threaded; the C cache is not thread-safe (Flask runs with `threaded=False`).
* LFU eviction is an O(capacity) linear scan, and old frequencies never decay (see recency results).
* Expiration is lazy: expired entries are removed only when accessed or evicted.
* Keys: 1–63 characters, no whitespace. The Python wrapper returns values up to 64 KB.
* Memory figures are estimates from `sizeof()` of the structures (value strings excluded),
  not measured process memory.
* Adaptive replay costs about 3 × window accesses per evaluation, and migration resets
  policy metadata (LFU counts restart at 1, reference bits at 1).
