"""
cache_engine.py - thin Python wrapper around the C caching library (ctypes).

All data structures and algorithms live in C. This file only:
  1. loads the compiled shared library,
  2. declares the C function signatures,
  3. converts Python strings <-> C strings.

Example:
    from cache_engine import Cache
    cache = Cache("lru", capacity=100, ttl=30)
    cache.put("user:1", '{"name": "Asha"}')
    cache.get("user:1")      # -> '{"name": "Asha"}'  (None on a miss)
    cache.stats()            # -> {'hits': 1, 'misses': 0, ...}
"""
import ctypes
import os
import sys

POLICIES = {"lru": 0, "lfu": 1, "second_chance": 2, "adaptive": 3}
POLICY_NAMES = ["LRU", "LFU", "Second Chance"]
MAX_KEY_LEN = 64
VALUE_BUFFER = 65536          # largest value get() can return through the wrapper


class EntryInfo(ctypes.Structure):       # mirrors EntryInfo in core/common.h
    _fields_ = [("key", ctypes.c_char * MAX_KEY_LEN), ("value", ctypes.c_char_p),
                ("expire_at", ctypes.c_double), ("frequency", ctypes.c_longlong),
                ("last_used", ctypes.c_longlong), ("ref_bit", ctypes.c_int),
                ("slot", ctypes.c_int), ("bucket", ctypes.c_int), ("in_use", ctypes.c_int),
                ("next_victim", ctypes.c_int)]


class CacheStats(ctypes.Structure):      # mirrors CacheStats in core/cache.h
    _fields_ = [("hits", ctypes.c_longlong), ("misses", ctypes.c_longlong),
                ("evictions", ctypes.c_longlong), ("expirations", ctypes.c_longlong),
                ("size", ctypes.c_int), ("capacity", ctypes.c_int), ("policy", ctypes.c_int),
                ("adaptive", ctypes.c_int), ("hand", ctypes.c_int), ("switches", ctypes.c_int),
                ("evaluations", ctypes.c_int), ("eval_seconds", ctypes.c_double),
                ("memory_bytes", ctypes.c_longlong), ("last_rates", ctypes.c_double * 3),
                ("dynamic", ctypes.c_int), ("current_interval", ctypes.c_int),
                ("early_evaluations", ctypes.c_int), ("lfu_aging_interval", ctypes.c_int),
                ("agings", ctypes.c_int)]


class SwitchRecord(ctypes.Structure):    # mirrors SwitchRecord in core/cache.h
    _fields_ = [("request_number", ctypes.c_longlong), ("from_policy", ctypes.c_int),
                ("to_policy", ctypes.c_int), ("hit_rates", ctypes.c_double * 3),
                ("hits_before", ctypes.c_longlong)]


def _load_library():
    here = os.path.dirname(os.path.abspath(__file__))
    name = "cache_engine.dll" if sys.platform == "win32" else "libcache_engine.so"
    path = os.path.join(here, "build", name)
    if not os.path.exists(path):
        raise OSError(f"{path} not found - run build.bat (Windows) or build.sh (Linux) first")
    lib = ctypes.CDLL(path)
    P, S, I, D = ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_double
    signatures = {
        "cache_create": (P, [I, I, D]),
        "cache_free": (None, [P]),
        "cache_get": (I, [P, S, ctypes.c_char_p, I]),
        "cache_put": (I, [P, S, S]),
        "cache_delete": (I, [P, S]),
        "cache_access": (I, [P, S]),
        "cache_reset": (None, [P]),
        "cache_get_stats": (None, [P, ctypes.POINTER(CacheStats)]),
        "cache_snapshot": (I, [P, ctypes.POINTER(EntryInfo), I]),
        "cache_last_trace": (S, [P]),
        "cache_set_tracing": (None, [P, I]),
        "cache_set_ttl": (None, [P, D]),
        "cache_run_sequence": (D, [P, S]),
        "cache_configure_adaptive": (I, [P, I, I, D]),
        "cache_set_adaptive_dynamic": (None, [P, I]),
        "cache_set_lfu_aging": (None, [P, I]),
        "cache_adaptive_reason": (S, [P]),
        "cache_switch_history": (I, [P, ctypes.POINTER(SwitchRecord), I]),
    }
    for name, (restype, argtypes) in signatures.items():
        function = getattr(lib, name)
        function.restype = restype
        function.argtypes = argtypes
    return lib


_lib = _load_library()


class Cache:
    """A cache backed by the C engine. policy: 'lru', 'lfu', 'second_chance' or 'adaptive'."""

    def __init__(self, policy="lru", capacity=100, ttl=0.0, lfu_aging=0):
        """lfu_aging: 0 = standard LFU, N = halve LFU frequencies every N lookups
        (also used by the LFU inside adaptive mode)."""
        if policy not in POLICIES:
            raise ValueError(f"policy must be one of {list(POLICIES)}")
        self._handle = _lib.cache_create(POLICIES[policy], int(capacity), float(ttl))
        if not self._handle:
            raise ValueError("invalid capacity/ttl (capacity >= 1, ttl >= 0)")
        if lfu_aging:
            _lib.cache_set_lfu_aging(self._handle, int(lfu_aging))
        self.capacity = int(capacity)
        self._buffer = ctypes.create_string_buffer(VALUE_BUFFER)

    # ---- basic operations ----
    def get(self, key):
        """Return the cached value, or None on a miss (expired entries are misses)."""
        result = _lib.cache_get(self._handle, key.encode(), self._buffer, VALUE_BUFFER)
        if result == -1:
            raise ValueError(f"invalid key: {key!r}")
        return self._buffer.value.decode() if result == 1 else None

    def put(self, key, value):
        """Store a value. Returns True if an older entry had to be evicted."""
        result = _lib.cache_put(self._handle, key.encode(), str(value).encode())
        if result == -1:
            raise ValueError(f"invalid key or value: {key!r}")
        return result == 1

    def delete(self, key):
        return _lib.cache_delete(self._handle, key.encode()) == 1

    def access(self, key):
        """Simulated request: get, and load the key on a miss. Returns True on a hit."""
        result = _lib.cache_access(self._handle, key.encode())
        if result == -1:
            raise ValueError(f"invalid key: {key!r}")
        return result == 1

    def reset(self):
        _lib.cache_reset(self._handle)

    def set_ttl(self, ttl):
        _lib.cache_set_ttl(self._handle, float(ttl))

    def set_tracing(self, on):
        _lib.cache_set_tracing(self._handle, 1 if on else 0)

    def configure_adaptive(self, window_size=200, interval=200, threshold=5.0, dynamic=False):
        """dynamic=False: original fixed interval. dynamic=True: interval grows while
        stable and an early evaluation runs when the live hit rate drops."""
        ok = _lib.cache_configure_adaptive(self._handle, int(window_size), int(interval),
                                           float(threshold)) == 1
        _lib.cache_set_adaptive_dynamic(self._handle, 1 if dynamic else 0)
        return ok

    def run_sequence(self, keys):
        """Access every key in order inside C. Returns elapsed seconds (C loop only)."""
        return _lib.cache_run_sequence(self._handle, " ".join(keys).encode())

    # ---- inspection ----
    def stats(self):
        s = CacheStats()
        _lib.cache_get_stats(self._handle, ctypes.byref(s))
        total = s.hits + s.misses
        return {
            "hits": s.hits, "misses": s.misses, "evictions": s.evictions,
            "expirations": s.expirations, "size": s.size, "capacity": s.capacity,
            "hit_rate": round(100.0 * s.hits / total, 2) if total else 0.0,
            "policy": POLICY_NAMES[s.policy], "adaptive": bool(s.adaptive), "hand": s.hand,
            "switches": s.switches, "evaluations": s.evaluations,
            "eval_ms": round(s.eval_seconds * 1000, 3),
            "memory_bytes_estimate": s.memory_bytes,
            "last_rates": {POLICY_NAMES[i]: round(s.last_rates[i], 2) for i in range(3)},
            "dynamic": bool(s.dynamic), "current_interval": s.current_interval,
            "early_evaluations": s.early_evaluations,
            "lfu_aging_interval": s.lfu_aging_interval, "agings": s.agings,
        }

    def snapshot(self):
        """Current C data structure as a list of dicts (order depends on policy)."""
        entries = (EntryInfo * self.capacity)()
        count = _lib.cache_snapshot(self._handle, entries, self.capacity)
        result = []
        for e in entries[:count]:
            result.append({
                "key": e.key.decode(), "value": e.value.decode() if e.value else None,
                "expire_at": e.expire_at, "frequency": e.frequency, "last_used": e.last_used,
                "ref_bit": e.ref_bit, "slot": e.slot, "bucket": e.bucket, "in_use": bool(e.in_use),
                "next_victim": bool(e.next_victim),
            })
        return result

    def trace(self):
        """Explanation lines written by C for the most recent operation."""
        return [line for line in _lib.cache_last_trace(self._handle).decode().split("\n") if line]

    def adaptive_reason(self):
        return _lib.cache_adaptive_reason(self._handle).decode()

    def switch_history(self):
        records = (SwitchRecord * 64)()
        count = _lib.cache_switch_history(self._handle, records, 64)
        return [{"request": r.request_number, "from": POLICY_NAMES[r.from_policy],
                 "to": POLICY_NAMES[r.to_policy],
                 "rates": [round(x, 2) for x in r.hit_rates],
                 "hits_before": r.hits_before} for r in records[:count]]

    def close(self):
        if getattr(self, "_handle", None):
            _lib.cache_free(self._handle)
            self._handle = None

    def __del__(self):
        self.close()
