"""
benchmark.py - reproducible offline benchmark (original vs optimized implementations).

Every mode gets the SAME key sequence, capacity and seed; only the C access loop is timed
(median of REPEATS runs). Outputs:
  benchmark_results.json        raw results
  docs/benchmark_summary.csv    one row per workload/seed/mode
  docs/benchmark_tables.md      Markdown tables used in BENCHMARK_REPORT.md
  docs/charts/*.png             charts for the report

Run:  python benchmark.py        (takes about a minute)
"""
import csv
import json
import os
import statistics

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

import workloads  # noqa: E402
from app import MODES, run_benchmark  # noqa: E402
from cache_engine import Cache  # noqa: E402

CAPACITY, REQUESTS, UNIQUE = 50, 50000, 500
INTERVAL, THRESHOLD, AGING, REPEATS = 500, 5.0, 10 * CAPACITY, 5
SEEDS = [42, 7, 2026]
COLORS = {"LRU": "#3d6fd9", "LFU": "#c98219", "LFU + aging": "#e8b863", "Second Chance": "#26906f",
          "Adaptive (fixed)": "#6c50c0", "Adaptive (dynamic)": "#aa98df"}
LABELS = [m[0] for m in MODES.values()]


def mean(values):
    return round(statistics.mean(values), 2)


def main():
    os.makedirs("docs/charts", exist_ok=True)
    raw, rows = [], []
    for workload in workloads.WORKLOADS:
        for seed in SEEDS:
            keys = workloads.generate(workload, REQUESTS, UNIQUE, seed)
            result = run_benchmark(keys, CAPACITY, INTERVAL, THRESHOLD, REPEATS, AGING)
            raw.append({"workload": workload, "seed": seed, **result})
            for r in result["results"]:
                rows.append({"workload": workload, "seed": seed, **{k: v for k, v in r.items() if k != "history"}})
        print("done", workload)

    with open("benchmark_results.json", "w") as f:
        json.dump({"config": {"capacity": CAPACITY, "requests": REQUESTS, "unique": UNIQUE,
                              "interval": INTERVAL, "threshold": THRESHOLD, "lfu_aging": AGING,
                              "repeats": REPEATS, "seeds": SEEDS}, "runs": raw}, f, indent=1)
    with open("docs/benchmark_summary.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        writer.writeheader()
        writer.writerows(rows)

    # ---- averages over the seeds ----
    def avg(workload, label, field):
        return mean([r[field] for r in rows if r["workload"] == workload and r["policy"] == label])

    lines = [f"Capacity {CAPACITY}, {REQUESTS:,} requests, {UNIQUE} key universe, adaptive window = interval = "
             f"{INTERVAL}, threshold {THRESHOLD} pts, LFU aging every {AGING} lookups, median of {REPEATS} runs, "
             f"mean over seeds {SEEDS}.\n", "### Hit rate (%)\n",
             "| Workload | " + " | ".join(LABELS) + " |", "|---" * (len(LABELS) + 1) + "|"]
    for w in workloads.WORKLOADS:
        lines.append(f"| {w} | " + " | ".join(str(avg(w, l, "hit_rate")) for l in LABELS) + " |")
    lines += ["", "### C execution time (ns per request)\n",
              "| Workload | " + " | ".join(LABELS) + " |", "|---" * (len(LABELS) + 1) + "|"]
    for w in workloads.WORKLOADS:
        lines.append(f"| {w} | " + " | ".join(str(avg(w, l, "ns_per_request")) for l in LABELS) + " |")
    lines += ["", "### Original vs optimized\n",
              "| Workload | LFU hit % | LFU+aging hit % | Δ | Fixed hit % | Dynamic hit % | Δ | Fixed evals | Dynamic evals (early) "
              "| Fixed eval ms | Dynamic eval ms | Fixed switches | Dynamic switches |",
              "|---" * 13 + "|"]
    for w in workloads.WORKLOADS:
        lfu, aged = avg(w, "LFU", "hit_rate"), avg(w, "LFU + aging", "hit_rate")
        fx, dy = avg(w, "Adaptive (fixed)", "hit_rate"), avg(w, "Adaptive (dynamic)", "hit_rate")
        lines.append(f"| {w} | {lfu} | {aged} | {aged - lfu:+.2f} | {fx} | {dy} | {dy - fx:+.2f} | "
                     f"{avg(w, 'Adaptive (fixed)', 'evaluations')} | {avg(w, 'Adaptive (dynamic)', 'evaluations')} "
                     f"({avg(w, 'Adaptive (dynamic)', 'early_evaluations')}) | {avg(w, 'Adaptive (fixed)', 'eval_ms')} | "
                     f"{avg(w, 'Adaptive (dynamic)', 'eval_ms')} | {avg(w, 'Adaptive (fixed)', 'switches')} | "
                     f"{avg(w, 'Adaptive (dynamic)', 'switches')} |")
    mem = {l: next(r["memory_bytes_estimate"] for r in rows if r["policy"] == l) for l in LABELS}
    lines += ["", "### Estimated structure memory (bytes, full cache, values excluded)\n",
              "| " + " | ".join(LABELS) + " |", "|---" * len(LABELS) + "|",
              "| " + " | ".join(str(mem[l]) for l in LABELS) + " |"]

    # ---- LFU aging sensitivity (seed 42) ----
    sweep = [0, 100, 250, 500, 1000, 2500, 5000]
    lines += ["", "### LFU aging interval sensitivity (hit %, seed 42; 0 = standard LFU)\n",
              "| Workload | " + " | ".join(str(a) for a in sweep) + " |", "|---" * (len(sweep) + 1) + "|"]
    aging_curves = {}
    for w in workloads.WORKLOADS:
        keys = workloads.generate(w, REQUESTS, UNIQUE, 42)
        curve = []
        for a in sweep:
            cache = Cache("lfu", CAPACITY, lfu_aging=a)
            cache.run_sequence(keys)
            curve.append(cache.stats()["hit_rate"])
            cache.close()
        aging_curves[w] = curve
        lines.append(f"| {w} | " + " | ".join(str(v) for v in curve) + " |")

    # ---- dynamic vs fixed across base intervals (changing workload, seed 42) ----
    lines += ["", "### Base interval sweep, changing workload (seed 42)\n",
              "| Base interval | Fixed hit % | Dynamic hit % | Fixed evals | Dynamic evals | Fixed eval ms | Dynamic eval ms |",
              "|---" * 7 + "|"]
    keys = workloads.generate("changing", REQUESTS, UNIQUE, 42)
    for base in [100, 250, 500, 1000]:
        out = {}
        for dynamic in (False, True):
            cache = Cache("adaptive", CAPACITY)
            cache.configure_adaptive(base, base, THRESHOLD, dynamic=dynamic)
            cache.run_sequence(keys)
            out[dynamic] = cache.stats()
            cache.close()
        lines.append(f"| {base} | {out[False]['hit_rate']} | {out[True]['hit_rate']} | {out[False]['evaluations']} | "
                     f"{out[True]['evaluations']} | {out[False]['eval_ms']} | {out[True]['eval_ms']} |")

    with open("docs/benchmark_tables.md", "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    make_charts(rows, aging_curves, sweep)
    print("\n".join(lines))


def grouped_bars(rows, field, title, ylabel, path, labels=LABELS):
    fig, ax = plt.subplots(figsize=(10, 4.2))
    width = 0.8 / len(labels)
    for i, label in enumerate(labels):
        values = [mean([r[field] for r in rows if r["workload"] == w and r["policy"] == label]) for w in workloads.WORKLOADS]
        ax.bar([x + i * width for x in range(len(workloads.WORKLOADS))], values, width, label=label, color=COLORS[label])
    ax.set_xticks([x + width * (len(labels) - 1) / 2 for x in range(len(workloads.WORKLOADS))])
    ax.set_xticklabels(workloads.WORKLOADS)
    ax.set_title(title, loc="left", fontsize=11, fontweight="bold")
    ax.set_ylabel(ylabel)
    ax.spines[["top", "right"]].set_visible(False)
    ax.grid(axis="y", color="#e6e8ec")
    ax.set_axisbelow(True)
    ax.legend(ncol=3, fontsize=8, frameon=False)
    fig.tight_layout()
    fig.savefig(path, dpi=160)
    plt.close(fig)


def make_charts(rows, aging_curves, sweep):
    grouped_bars(rows, "hit_rate", "Hit rate by workload (mean of 3 seeds)", "hit rate (%)", "docs/charts/hit_rate.png")
    grouped_bars(rows, "ns_per_request", "C execution time per request", "ns / request", "docs/charts/time.png")
    grouped_bars(rows, "eval_ms", "Adaptive evaluation overhead: fixed vs dynamic", "ms per 50k requests",
                 "docs/charts/eval_overhead.png", labels=["Adaptive (fixed)", "Adaptive (dynamic)"])
    fig, ax = plt.subplots(figsize=(10, 4))
    for w, curve in aging_curves.items():
        ax.plot(range(len(sweep)), curve, marker="o", label=w)
    ax.set_xticks(range(len(sweep)))
    ax.set_xticklabels(["off" if a == 0 else str(a) for a in sweep])
    ax.set_xlabel("LFU aging interval (lookups)")
    ax.set_ylabel("hit rate (%)")
    ax.set_title("LFU aging sensitivity (seed 42)", loc="left", fontsize=11, fontweight="bold")
    ax.spines[["top", "right"]].set_visible(False)
    ax.grid(color="#e6e8ec")
    ax.legend(ncol=3, fontsize=8, frameon=False)
    fig.tight_layout()
    fig.savefig("docs/charts/aging_sensitivity.png", dpi=160)
    plt.close(fig)


if __name__ == "__main__":
    main()
