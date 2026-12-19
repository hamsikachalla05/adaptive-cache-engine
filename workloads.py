"""
workloads.py - request-sequence generators for benchmarks (deterministic for a given seed).
Each function returns a list of string keys.
"""
import random

WORKLOADS = ["recency", "frequency", "uniform", "sequential", "mixed", "changing"]


def _zipf_weights(n, skew=1.0):
    return [1.0 / (rank + 1) ** skew for rank in range(n)]


def recency(n, unique, rng):
    """Sliding working set: recently used keys are likely to be used again."""
    window = max(4, unique // 10)
    keys = []
    for i in range(n):
        base = (i * unique) // n            # the working set drifts across the key space
        keys.append(f"k{(base + rng.randrange(window)) % unique}")
    return keys


def frequency(n, unique, rng):
    """Zipf-like popularity: a few keys are requested far more often, forever."""
    return [f"k{i}" for i in rng.choices(range(unique), weights=_zipf_weights(unique), k=n)]


def uniform(n, unique, rng):
    return [f"k{rng.randrange(unique)}" for _ in range(n)]


def sequential(n, unique, rng):
    """Loop over all keys in order (a scan). Bad for LRU when unique > capacity."""
    return [f"k{i % unique}" for i in range(n)]


def mixed(n, unique, rng):
    """70% popular (Zipf) keys mixed with 30% one-time scan keys."""
    weights = _zipf_weights(unique)
    keys = []
    for i in range(n):
        if rng.random() < 0.7:
            keys.append(f"k{rng.choices(range(unique), weights=weights)[0]}")
        else:
            keys.append(f"scan{i}")
    return keys


def changing(n, unique, rng):
    """Three phases: frequency-heavy, then mixed with scans, then recency-heavy."""
    third = n // 3
    return frequency(third, unique, rng) + mixed(third, unique, rng) + recency(n - 2 * third, unique, rng)


def generate(name, n, unique, seed):
    if name not in WORKLOADS:
        raise ValueError(f"unknown workload {name}")
    return globals()[name](int(n), max(1, int(unique)), random.Random(int(seed)))
