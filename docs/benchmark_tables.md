Capacity 50, 50,000 requests, 500 key universe, adaptive window = interval = 500, threshold 5.0 pts, LFU aging every 500 lookups, median of 5 runs, mean over seeds [42, 7, 2026].

### Hit rate (%)

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | 97.0 | 11.81 | 77.19 | 96.55 | 97.0 | 97.0 |
| frequency | 53.59 | 62.45 | 61.96 | 52.05 | 57.47 | 56.82 |
| uniform | 10.13 | 9.97 | 10.05 | 10.12 | 10.13 | 10.13 |
| sequential | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 |
| mixed | 31.08 | 43.34 | 39.64 | 29.66 | 40.53 | 36.86 |
| changing | 59.39 | 39.36 | 50.99 | 58.25 | 59.1 | 56.01 |

### C execution time (ns per request)

| Workload | LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|---|
| recency | 86.87 | 504.0 | 202.57 | 93.43 | 488.73 | 171.57 |
| frequency | 300.57 | 283.57 | 317.23 | 286.6 | 1355.43 | 609.93 |
| uniform | 462.57 | 516.3 | 626.07 | 447.67 | 1965.97 | 744.93 |
| sequential | 489.1 | 546.83 | 555.47 | 449.0 | 1957.63 | 709.93 |
| mixed | 428.3 | 389.73 | 466.3 | 401.2 | 1781.2 | 752.9 |
| changing | 277.57 | 372.43 | 368.77 | 271.07 | 1267.53 | 709.63 |

### Original vs optimized

| Workload | LFU hit % | LFU+aging hit % | Δ | Fixed hit % | Dynamic hit % | Δ | Fixed evals | Dynamic evals (early) | Fixed eval ms | Dynamic eval ms | Fixed switches | Dynamic switches |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| recency | 11.81 | 77.19 | +65.38 | 97.0 | 97.0 | +0.00 | 100 | 14 (0) | 18.93 | 3.17 | 0 | 0 |
| frequency | 62.45 | 61.96 | -0.49 | 57.47 | 56.82 | -0.65 | 100 | 27 (5) | 51.31 | 14.15 | 1 | 0.67 |
| uniform | 9.97 | 10.05 | +0.08 | 10.13 | 10.13 | +0.00 | 100 | 14 (0) | 78.17 | 10.97 | 0 | 0 |
| sequential | 0.0 | 0.0 | +0.00 | 0.0 | 0.0 | +0.00 | 100 | 14 (0) | 72.74 | 9.6 | 0 | 0 |
| mixed | 43.34 | 39.64 | -3.70 | 40.53 | 36.86 | -3.67 | 100 | 23 (2.67) | 66.56 | 15.14 | 1 | 0.67 |
| changing | 39.36 | 50.99 | +11.63 | 59.1 | 56.01 | -3.09 | 100 | 34 (10) | 47.39 | 17.3 | 2 | 2 |

### Estimated structure memory (bytes, full cache, values excluded)

| LRU | LFU | LFU + aging | Second Chance | Adaptive (fixed) | Adaptive (dynamic) |
|---|---|---|---|---|---|
| 17544 | 17768 | 17768 | 16952 | 49544 | 49544 |

### LFU aging interval sensitivity (hit %, seed 42; 0 = standard LFU)

| Workload | 0 | 100 | 250 | 500 | 1000 | 2500 | 5000 |
|---|---|---|---|---|---|---|---|
| recency | 11.86 | 96.92 | 92.41 | 77.21 | 53.75 | 27.37 | 16.08 |
| frequency | 62.17 | 54.46 | 58.23 | 61.65 | 64.76 | 64.34 | 63.77 |
| uniform | 10.03 | 10.12 | 10.04 | 10.06 | 10.13 | 10.24 | 10.07 |
| sequential | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 |
| mixed | 43.74 | 32.36 | 36.09 | 39.46 | 43.13 | 44.54 | 44.01 |
| changing | 39.08 | 59.97 | 56.78 | 50.76 | 46.31 | 41.11 | 39.82 |

### Base interval sweep, changing workload (seed 42)

| Base interval | Fixed hit % | Dynamic hit % | Fixed evals | Dynamic evals | Fixed eval ms | Dynamic eval ms |
|---|---|---|---|---|---|---|
| 100 | 59.18 | 59.18 | 500 | 203 | 52.568 | 26.375 |
| 250 | 59.18 | 59.18 | 200 | 67 | 58.348 | 17.815 |
| 500 | 58.0 | 61.25 | 100 | 28 | 51.061 | 15.46 |
| 1000 | 64.91 | 63.29 | 50 | 15 | 44.872 | 13.968 |
