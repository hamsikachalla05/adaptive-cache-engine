"""
app.py - Flask backend for the dashboard. Every cache operation goes to the C engine
through cache_engine.py; this file only handles HTTP and JSON.

Run:  python app.py   then open http://127.0.0.1:5000
"""
import json
import statistics
import time

from flask import Flask, jsonify, request, send_from_directory

import workloads
from cache_engine import Cache

app = Flask(__name__, static_folder="static")

# Every mode the dashboard offers: (label, C policy, LFU aging on?, dynamic adaptive?)
MODES = {
    "lru":              ("LRU", "lru", False, False),
    "lfu":              ("LFU", "lfu", False, False),
    "lfu_aging":        ("LFU + aging", "lfu", True, False),
    "second_chance":    ("Second Chance", "second_chance", False, False),
    "adaptive":         ("Adaptive (fixed)", "adaptive", False, False),
    "adaptive_dynamic": ("Adaptive (dynamic)", "adaptive", False, True),
}


def make_cache(mode, capacity, ttl=0.0, window=200, interval=200, threshold=5.0, aging=0):
    """Create a C-backed cache for a dashboard mode name."""
    label, policy, uses_aging, dynamic = MODES[mode]
    cache = Cache(policy, capacity, ttl, lfu_aging=aging if uses_aging else 0)
    if policy == "adaptive":
        cache.configure_adaptive(window, interval, threshold, dynamic=dynamic)
    return cache


# ---------------- shared state (single-user demo app) ----------------
simulator = {"cache": None, "mode": "lru"}
demo = {"cache": make_cache("lru", 50, ttl=10), "mode": "lru", "ttl": 10.0}


def number(data, name, default, low, high, kind=int):
    """Read a numeric field from JSON and clamp it to a safe range."""
    try:
        value = kind(data.get(name, default))
    except (TypeError, ValueError):
        value = default
    return max(low, min(high, value))


def policy_segments(history, total_requests, total_hits):
    """Turn the C engine's switch history into Gantt segments:
    which policy was active for which request range, its live hit rate there,
    and why it was chosen. Adaptive mode always starts with LRU."""
    segments, start, hits_start = [], 1, 0
    policy, reason = "LRU", "Starting policy (no evaluation yet)"
    for h in history:
        end = h["request"] - 1
        if end >= start:
            segments.append({"policy": policy, "start": start, "end": end, "reason": reason,
                             "hit_rate": round(100 * (h["hits_before"] - hits_start) / (end - start + 1), 1)})
        names = ["LRU", "LFU", "Second Chance"]
        rates = dict(zip(names, h["rates"]))
        reason = (f"Switched from {h['from']}: replay hit rate {rates[h['to']]}% vs "
                  f"{rates[h['from']]}% (+{rates[h['to']] - rates[h['from']]:.1f} pts)")
        policy, start, hits_start = h["to"], h["request"], h["hits_before"]
    if total_requests >= start:
        segments.append({"policy": policy, "start": start, "end": total_requests, "reason": reason,
                         "hit_rate": round(100 * (total_hits - hits_start) / (total_requests - start + 1), 1)})
    return segments


def simulator_state(extra=None):
    cache = simulator["cache"]
    stats = cache.stats()
    history = cache.switch_history()
    state = {
        "mode": simulator["mode"],
        "mode_label": MODES[simulator["mode"]][0],
        "stats": stats,
        "entries": cache.snapshot(),
        "trace": cache.trace(),
        "reason": cache.adaptive_reason() if MODES[simulator["mode"]][1] == "adaptive" else "",
        "history": history,
        "segments": policy_segments(history, stats["hits"] + stats["misses"], stats["hits"]),
    }
    state.update(extra or {})
    return state


@app.route("/")
def index():
    return send_from_directory("static", "index.html")


# ---------------- A. simulator ----------------
@app.post("/api/sim/reset")
def sim_reset():
    data = request.get_json(silent=True) or {}
    mode = data.get("policy", "lru")
    if mode not in MODES:
        return jsonify(error="unknown policy"), 400
    if simulator["cache"]:
        simulator["cache"].close()
    interval = number(data, "interval", 12, 2, 500)
    cache = make_cache(mode, number(data, "capacity", 4, 1, 16),
                       window=number(data, "window", 12, 2, 500), interval=interval,
                       threshold=number(data, "threshold", 5.0, 0, 100, float),
                       aging=number(data, "aging", 8, 1, 10000))
    cache.set_tracing(True)
    simulator.update(cache=cache, mode=mode)
    return jsonify(simulator_state())


@app.post("/api/sim/request")
def sim_request():
    key = str((request.get_json(silent=True) or {}).get("key", "")).strip()
    try:
        hit = simulator["cache"].access(key)
    except ValueError:
        return jsonify(error="key must be 1-63 characters with no spaces"), 400
    return jsonify(simulator_state({"key": key, "hit": hit}))


@app.get("/api/sim/state")
def sim_state():
    return jsonify(simulator_state())


# ---------------- B. benchmark ----------------
@app.post("/api/benchmark")
def benchmark():
    data = request.get_json(silent=True) or {}
    capacity = number(data, "capacity", 50, 1, 10000)
    if data.get("workload") == "custom":
        keys = str(data.get("custom", "")).replace(",", " ").split()
        if not keys or any(len(k) >= 64 for k in keys):
            return jsonify(error="enter keys separated by spaces (each under 64 chars)"), 400
    else:
        try:
            keys = workloads.generate(data.get("workload", "mixed"),
                                      number(data, "requests", 20000, 10, 500000),
                                      number(data, "unique", 500, 1, 100000),
                                      number(data, "seed", 42, 0, 10**9))
        except ValueError as error:
            return jsonify(error=str(error)), 400
    return jsonify(run_benchmark(keys, capacity, number(data, "interval", 500, 10, 100000),
                                 number(data, "threshold", 5.0, 0, 100, float),
                                 number(data, "repeats", 5, 1, 20),
                                 number(data, "aging", 10 * capacity, 1, 10**7)))


def run_benchmark(keys, capacity, interval, threshold, repeats, aging, points=25):
    """Run the same key sequence through every mode; time only the C access loop.
    The sequence is fed in `points` chunks so we can also record the hit rate of
    each chunk (hit rate over time); chunk times are summed."""
    results = []
    chunk = max(1, -(-len(keys) // points))           # ceiling division
    for mode, (label, policy, _, _) in MODES.items():
        times = []
        for _ in range(repeats):                      # identical, fresh cache each run
            cache = make_cache(mode, capacity, window=interval, interval=interval,
                               threshold=threshold, aging=aging)
            elapsed, curve, previous_hits = 0.0, [], 0
            for i in range(0, len(keys), chunk):
                part = keys[i:i + chunk]
                elapsed += cache.run_sequence(part)
                hits = cache.stats()["hits"]
                curve.append(round(100 * (hits - previous_hits) / len(part), 2))
                previous_hits = hits
            times.append(elapsed)
            stats = cache.stats()
            history = cache.switch_history()
            cache.close()
        median = statistics.median(times)
        adaptive = policy == "adaptive"
        results.append({
            "mode": mode, "policy": label,
            "requests": len(keys), "hits": stats["hits"], "misses": stats["misses"],
            "hit_rate": stats["hit_rate"], "evictions": stats["evictions"],
            "time_ms": round(median * 1000, 3),
            "ns_per_request": round(median * 1e9 / len(keys), 1),
            "memory_bytes_estimate": stats["memory_bytes_estimate"],
            "eval_ms": stats["eval_ms"] if adaptive else 0,
            "evaluations": stats["evaluations"] if adaptive else 0,
            "early_evaluations": stats["early_evaluations"] if adaptive else 0,
            "switches": stats["switches"], "agings": stats["agings"],
            "final_policy": stats["policy"],
            "history": history if adaptive else [],
            "segments": policy_segments(history, len(keys), stats["hits"]) if adaptive else [],
            "curve": curve,
        })
    best = max(results, key=lambda r: r["hit_rate"])
    return {"results": results, "best": best["policy"], "repeats": repeats, "capacity": capacity,
            "unique_keys": len(set(keys)), "aging_interval": aging, "interval": interval,
            "curve_step": chunk}


# ---------------- D. API caching demo ----------------
def slow_product_lookup(key, delay_ms):
    """SIMULATED expensive backend call: sleeps for an artificial delay, then
    builds a small JSON record. It is not a real external API."""
    time.sleep(delay_ms / 1000.0)
    return json.dumps({"id": key, "name": f"Product {key}", "price": (sum(map(ord, key)) % 900) + 99,
                       "generated_at": round(time.time(), 3)})


@app.post("/api/demo/config")
def demo_config():
    data = request.get_json(silent=True) or {}
    mode = data.get("policy", "lru")
    if mode not in MODES:
        return jsonify(error="unknown policy"), 400
    ttl = number(data, "ttl", 10.0, 0, 3600, float)
    demo["cache"].close()
    demo.update(cache=make_cache(mode, 50, ttl=ttl, aging=500), mode=mode, ttl=ttl)
    return jsonify(policy=MODES[mode][0], ttl=ttl, stats=demo["cache"].stats())


@app.post("/api/demo/fetch")
def demo_fetch():
    data = request.get_json(silent=True) or {}
    key = str(data.get("key", "")).strip()
    use_cache = data.get("mode", "cached") == "cached"
    delay_ms = number(data, "delay_ms", 300, 0, 5000)
    cache = demo["cache"]
    start = time.perf_counter()
    try:
        if use_cache:
            expirations_before = cache.stats()["expirations"]
            value = cache.get(key)
            status = "HIT" if value is not None else "MISS"
            if value is None and cache.stats()["expirations"] > expirations_before:
                status = "EXPIRED"                    # miss caused by TTL, not by absence
            if value is None:
                value = slow_product_lookup(key, delay_ms)
                cache.put(key, value)
        else:
            if not key or " " in key or len(key) >= 64:
                raise ValueError
            value, status = slow_product_lookup(key, delay_ms), "NO CACHE"
    except ValueError:
        return jsonify(error="key must be 1-63 characters with no spaces"), 400
    latency_ms = (time.perf_counter() - start) * 1000
    return jsonify(key=key, status=status, latency_ms=round(latency_ms, 3), response=json.loads(value),
                   policy=MODES[demo["mode"]][0], ttl=demo["ttl"], stats=cache.stats())


simulator["cache"] = make_cache("lru", 4)
simulator["cache"].set_tracing(True)

if __name__ == "__main__":
    app.run(debug=False, threaded=False)   # single-threaded: the C cache is not thread-safe
