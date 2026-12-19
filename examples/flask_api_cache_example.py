"""
Minimal example: another Flask app reusing the C cache library to cache API responses.

Run from the project folder:  python examples/flask_api_cache_example.py
Then open: http://127.0.0.1:5001/weather/london  (first call slow, repeats fast for 30 s)
"""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from flask import Flask, jsonify  # noqa: E402
from cache_engine import Cache    # noqa: E402

app = Flask(__name__)
cache = Cache("lru", capacity=100, ttl=30)      # keep up to 100 responses for 30 seconds


def expensive_report(city):
    time.sleep(0.5)                              # stand-in for a slow database/API call
    return {"city": city, "forecast": "sunny", "computed_at": time.time()}


@app.get("/weather/<city>")
def weather(city):
    cached = cache.get(f"weather:{city}")
    if cached is not None:
        return jsonify(source="cache", data=json.loads(cached))
    data = expensive_report(city)
    cache.put(f"weather:{city}", json.dumps(data))
    return jsonify(source="backend", data=data)


@app.get("/cache-stats")
def cache_stats():
    return jsonify(cache.stats())


if __name__ == "__main__":
    app.run(port=5001)
