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

# ---------------- shared state (single-user demo app) ----------------
simulator = {"cache": None, "policy": "lru"}
demo = {"cache": Cache("lru", capacity=50, ttl=10), "policy": "lru", "ttl": 10.0}


def new_simulator(policy="lru", capacity=4, window=12, interval=12, threshold=5.0):
    if simulator["cache"]:
        simulator["cache"].close()
    cache = Cache(policy, capacity)
    if policy == "adaptive":
        cache.configure_adaptive(window, interval, threshold)
    cache.set_tracing(True)
    simulator.update(cache=cache, policy=policy)


def simulator_state(extra=None):
    cache = simulator["cache"]
    state = {
        "mode": simulator["policy"],
        "stats": cache.stats(),
        "entries": cache.snapshot(),
        "trace": cache.trace(),
        "reason": cache.adaptive_reason() if simulator["policy"] == "adaptive" else "",
        "history": cache.switch_history(),
    }
    state.update(extra or {})
    return state


def number(data, name, default, low, high, kind=int):
    """Read a numeric field from JSON and clamp it to a safe range."""
    try:
        value = kind(data.get(name, default))
    except (TypeError, ValueError):
        value = default
    return max(low, min(high, value))


@app.route("/")
def index():
    return send_from_directory("static", "index.html")


# ---------------- A. simulator ----------------
@app.post("/api/sim/reset")
def sim_reset():
    data = request.get_json(silent=True) or {}
    policy = data.get("policy", "lru")
    if policy not in ("lru", "lfu", "second_chance", "adaptive"):
        return jsonify(error="unknown policy"), 400
    new_simulator(policy, number(data, "capacity", 4, 1, 16),
                  number(data, "window", 12, 2, 500), number(data, "interval", 12, 2, 500),
                  number(data, "threshold", 5.0, 0, 100, float))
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
                                 number(data, "repeats", 5, 1, 20)))


def run_benchmark(keys, capacity, interval, threshold, repeats):
    """Run the same key sequence through every policy; time only the C access loop."""
    results = []
    for policy in ("lru", "lfu", "second_chance", "adaptive"):
        times = []
        for _ in range(repeats):                      # identical, fresh cache each run
            cache = Cache(policy, capacity)
            if policy == "adaptive":
                cache.configure_adaptive(interval, interval, threshold)
            times.append(cache.run_sequence(keys))
            stats = cache.stats()
            history = cache.switch_history()
            cache.close()
        median = statistics.median(times)
        results.append({
            "policy": "Adaptive" if policy == "adaptive" else stats["policy"],
            "requests": len(keys), "hits": stats["hits"], "misses": stats["misses"],
            "hit_rate": stats["hit_rate"], "evictions": stats["evictions"],
            "time_ms": round(median * 1000, 3),
            "ns_per_request": round(median * 1e9 / len(keys), 1),
            "memory_bytes_estimate": stats["memory_bytes_estimate"],
            "eval_ms": stats["eval_ms"] if policy == "adaptive" else 0,
            "switches": stats["switches"], "final_policy": stats["policy"],
            "history": history if policy == "adaptive" else [],
        })
    best = max(results, key=lambda r: r["hit_rate"])
    return {"results": results, "best": best["policy"], "repeats": repeats,
            "capacity": capacity, "unique_keys": len(set(keys))}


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
    policy = data.get("policy", "lru")
    if policy not in ("lru", "lfu", "second_chance", "adaptive"):
        return jsonify(error="unknown policy"), 400
    ttl = number(data, "ttl", 10.0, 0, 3600, float)
    demo["cache"].close()
    demo.update(cache=Cache(policy, capacity=50, ttl=ttl), policy=policy, ttl=ttl)
    return jsonify(policy=policy, ttl=ttl, stats=demo["cache"].stats())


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
            value = cache.get(key)
            status = "HIT" if value is not None else "MISS"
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
                   policy=cache.stats()["policy"], ttl=demo["ttl"], stats=cache.stats())


new_simulator()

if __name__ == "__main__":
    app.run(debug=False, threaded=False)   # single-threaded: the C cache is not thread-safe
