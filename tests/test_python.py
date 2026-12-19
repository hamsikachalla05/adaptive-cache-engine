"""
Tests for the Python wrapper and the Flask endpoints.
Run from the project folder:  python -m unittest discover tests -v
"""
import os
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from cache_engine import Cache  # noqa: E402
import app as webapp            # noqa: E402
import workloads                # noqa: E402


class WrapperTests(unittest.TestCase):
    def test_get_put_delete(self):
        cache = Cache("lru", capacity=2)
        self.assertIsNone(cache.get("a"))
        cache.put("a", "1")
        self.assertEqual(cache.get("a"), "1")
        self.assertTrue(cache.delete("a"))
        self.assertIsNone(cache.get("a"))

    def test_lru_eviction_via_wrapper(self):
        cache = Cache("lru", capacity=2)
        cache.put("a", "1")
        cache.put("b", "2")
        cache.get("a")                      # b is now least recently used
        self.assertTrue(cache.put("c", "3"))
        self.assertEqual([e["key"] for e in cache.snapshot()], ["c", "a"])

    def test_stats_and_values_with_quotes(self):
        cache = Cache("lfu", capacity=3)
        cache.put("x", '{"msg": "hello"}')
        self.assertEqual(cache.get("x"), '{"msg": "hello"}')
        cache.get("missing")
        s = cache.stats()
        self.assertEqual((s["hits"], s["misses"], s["hit_rate"]), (1, 1, 50.0))

    def test_ttl_real_clock(self):
        cache = Cache("second_chance", capacity=2, ttl=0.05)
        cache.put("a", "1")
        self.assertEqual(cache.get("a"), "1")
        time.sleep(0.08)
        self.assertIsNone(cache.get("a"))
        self.assertEqual(cache.stats()["expirations"], 1)

    def test_invalid_inputs(self):
        with self.assertRaises(ValueError):
            Cache("fifo")
        with self.assertRaises(ValueError):
            Cache("lru", capacity=0)
        cache = Cache("lru", capacity=2)
        with self.assertRaises(ValueError):
            cache.get("has space")
        with self.assertRaises(ValueError):
            cache.put("k" * 80, "v")

    def test_run_sequence_and_adaptive(self):
        keys = workloads.generate("changing", 6000, 300, 1)
        cache = Cache("adaptive", capacity=30)
        cache.configure_adaptive(300, 300, 5.0)
        elapsed = cache.run_sequence(keys)
        s = cache.stats()
        self.assertGreater(elapsed, 0)
        self.assertEqual(s["hits"] + s["misses"], 6000)
        self.assertEqual(s["evaluations"], 20)
        self.assertEqual(len(cache.switch_history()), s["switches"])

    def test_lfu_aging_via_wrapper(self):
        keys = "A A A B C D".split()                # same sequence as the C test
        standard, aged = Cache("lfu", 3), Cache("lfu", 3, lfu_aging=4)
        standard.run_sequence(keys)
        aged.run_sequence(keys)
        self.assertIn("A", [e["key"] for e in standard.snapshot()])
        self.assertNotIn("A", [e["key"] for e in aged.snapshot()])
        self.assertEqual(aged.stats()["agings"], 1)

    def test_dynamic_adaptive_fewer_evaluations_when_stable(self):
        keys = ["SAME"] * 2000
        fixed, dynamic = Cache("adaptive", 4), Cache("adaptive", 4)
        fixed.configure_adaptive(50, 50, 5.0)
        dynamic.configure_adaptive(50, 50, 5.0, dynamic=True)
        fixed.run_sequence(keys)
        dynamic.run_sequence(keys)
        self.assertEqual(fixed.stats()["evaluations"], 40)
        self.assertLess(dynamic.stats()["evaluations"], 10)
        self.assertTrue(dynamic.stats()["dynamic"])

    def test_workloads_deterministic(self):
        self.assertEqual(workloads.generate("mixed", 100, 20, 7), workloads.generate("mixed", 100, 20, 7))


class FlaskTests(unittest.TestCase):
    def setUp(self):
        self.client = webapp.app.test_client()

    def test_index(self):
        self.assertEqual(self.client.get("/").status_code, 200)

    def test_simulator_second_chance(self):
        self.client.post("/api/sim/reset", json={"policy": "second_chance", "capacity": 2})
        for key in ["A", "B", "C"]:
            data = self.client.post("/api/sim/request", json={"key": key}).get_json()
        self.assertFalse(data["hit"])
        self.assertEqual([e["key"] for e in data["entries"]], ["C", "B"])
        self.assertTrue(any("SECOND CHANCE" in line for line in data["trace"]))
        bad = self.client.post("/api/sim/request", json={"key": "a b"})
        self.assertEqual(bad.status_code, 400)

    def test_benchmark(self):
        data = self.client.post("/api/benchmark", json={"workload": "frequency", "capacity": 20,
                                                        "requests": 3000, "unique": 200,
                                                        "repeats": 2}).get_json()
        self.assertEqual([r["policy"] for r in data["results"]],
                         ["LRU", "LFU", "LFU + aging", "Second Chance", "Adaptive (fixed)", "Adaptive (dynamic)"])
        self.assertTrue(all(r["requests"] == 3000 for r in data["results"]))
        custom = self.client.post("/api/benchmark", json={"workload": "custom", "capacity": 2,
                                                          "custom": "A B A C A B", "repeats": 1}).get_json()
        lru = custom["results"][0]
        self.assertEqual((lru["hits"], lru["misses"]), (2, 4))   # traced by hand

    def test_policy_timeline_segments(self):
        self.client.post("/api/sim/reset", json={"policy": "adaptive", "capacity": 2, "window": 12, "interval": 12})
        for key in "H H X1 X2 H X3 X4 H X5 X6 H X7 H X8 X9 H".split():
            data = self.client.post("/api/sim/request", json={"key": key}).get_json()
        segments = data["segments"]
        self.assertEqual([s["policy"] for s in segments], ["LRU", "LFU"])
        self.assertEqual((segments[0]["start"], segments[0]["end"], segments[1]["end"]), (1, 11, 16))
        hits = sum(round(s["hit_rate"] * (s["end"] - s["start"] + 1) / 100) for s in segments)
        self.assertEqual(hits, data["stats"]["hits"])     # segments account for every hit

    def test_api_demo_cache_hit_and_ttl(self):
        self.client.post("/api/demo/config", json={"policy": "lru", "ttl": 0.2})
        first = self.client.post("/api/demo/fetch", json={"key": "p1", "delay_ms": 100}).get_json()
        second = self.client.post("/api/demo/fetch", json={"key": "p1", "delay_ms": 100}).get_json()
        self.assertEqual((first["status"], second["status"]), ("MISS", "HIT"))
        self.assertGreaterEqual(first["latency_ms"], 100)
        self.assertLess(second["latency_ms"], first["latency_ms"])
        time.sleep(0.25)
        third = self.client.post("/api/demo/fetch", json={"key": "p1", "delay_ms": 10}).get_json()
        self.assertEqual(third["status"], "EXPIRED")       # TTL expired
        uncached = self.client.post("/api/demo/fetch", json={"key": "p1", "mode": "uncached",
                                                             "delay_ms": 10}).get_json()
        self.assertEqual(uncached["status"], "NO CACHE")


if __name__ == "__main__":
    unittest.main()
