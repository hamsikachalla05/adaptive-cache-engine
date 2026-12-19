"""
trace_tables.py - writes docs/FRAME_TRACES.md: step-by-step tables showing what is in each
cache frame (slot) after every request, for every policy.

Every row comes from the real C engine (snapshot + trace after each request), so the tables
always match the code. Run:  python trace_tables.py
"""
from cache_engine import Cache

# Classic page-reference string from OS textbooks, so results can be compared with class notes.
TEXTBOOK = "7 0 1 2 0 3 0 4 2 3 0 3 2".split()


def run(policy, keys, capacity, **options):
    """Feed keys one by one; return a list of (key, hit, entries, stats, trace) per step."""
    cache = Cache(policy, capacity, lfu_aging=options.get("aging", 0))
    if policy == "adaptive":
        cache.configure_adaptive(options["window"], options["interval"], 5.0, dynamic=options.get("dynamic", False))
    cache.set_tracing(True)
    steps = []
    for key in keys:
        hit = cache.access(key)
        steps.append((key, hit, cache.snapshot(), cache.stats(), cache.trace()))
    cache.close()
    return steps


def quoted_after(trace, prefix):
    for line in trace:
        if line.startswith(prefix) and "'" in line:
            return line.split("'")[1]
    return ""


def result(hit, trace):
    if hit:
        return "**HIT**"
    return "MISS (expired)" if any(l.startswith("EXPIRED") for l in trace) else "MISS"


def footer(steps):
    s = steps[-1][3]
    plural = lambda n, word: f"{n} {word}{'' if n == 1 else 's'}"
    return (f"\n\n**Total:** {plural(s['hits'], 'hit')}, {plural(s['misses'], 'miss').replace('misss', 'misses')}, "
            f"hit rate {s['hit_rate']}%, {plural(s['evictions'], 'eviction')}.\n")


def lru_table(keys, capacity):
    steps = run("lru", keys, capacity)
    rows = ["| Step | Request | Result | List after (MRU → LRU) | Evicted | What happened |", "|---|---|---|---|---|---|"]
    for i, (key, hit, entries, _, trace) in enumerate(steps, 1):
        order = " → ".join(e["key"] for e in entries)
        note = "moved to front (most recent)" if hit else ("inserted at front" + (", tail node removed" if quoted_after(trace, "EVICT") else ""))
        rows.append(f"| {i} | {key} | {result(hit, trace)} | {order} | {quoted_after(trace, 'EVICT') or '—'} | {note} |")
    return "\n".join(rows) + footer(steps)


def lfu_table(keys, capacity, aging=0):
    steps = run("lfu", keys, capacity, aging=aging)
    head = " | ".join(f"Frame {i}" for i in range(capacity))
    rows = [f"| Step | Request | Result | {head} | Evicted | What happened |", "|---" * (capacity + 5) + "|"]
    for i, (key, hit, entries, _, trace) in enumerate(steps, 1):
        frames = " | ".join(f"{e['key']} (f={e['frequency']}, t={e['last_used']})" if e["in_use"] else "—" for e in entries)
        notes = []
        if any(l.startswith("AGING") for l in trace):
            notes.append("aging: all counts halved")
        if any(l.startswith("TIE") for l in trace):
            notes.append("tie on lowest frequency, oldest t evicted")
        notes.append("frequency +1" if hit else "new entry, f=1")
        rows.append(f"| {i} | {key} | {result(hit, trace)} | {frames} | {quoted_after(trace, 'EVICT') or '—'} | {'; '.join(notes)} |")
    return "\n".join(rows) + footer(steps)


def sc_table(keys, capacity):
    steps = run("second_chance", keys, capacity)
    head = " | ".join(f"Frame {i}" for i in range(capacity))
    rows = [f"| Step | Request | Result | {head} | Hand after | Evicted | What happened |", "|---" * (capacity + 6) + "|"]
    for i, (key, hit, entries, stats, trace) in enumerate(steps, 1):
        frames = " | ".join(f"{e['key']} (r={e['ref_bit']})" if e["in_use"] else "—" for e in entries)
        chances = [l.split("'")[1] for l in trace if l.startswith("SECOND CHANCE")]
        if hit:
            note = "ref bit set to 1"
        elif chances:
            note = f"second chance to {', '.join(chances)} (bit 1 → 0), then evict first frame with bit 0"
        elif quoted_after(trace, "EVICT"):
            note = "hand found bit 0, evicted"
        else:
            note = "empty frame used"
        rows.append(f"| {i} | {key} | {result(hit, trace)} | {frames} | {stats['hand']} | {quoted_after(trace, 'EVICT') or '—'} | {note} |")
    return "\n".join(rows) + footer(steps)


def adaptive_table(keys, capacity, window, interval, dynamic):
    steps = run("adaptive", keys, capacity, window=window, interval=interval, dynamic=dynamic)
    rows = ["| Step | Request | Result | Active policy | Cache contents | Adaptive event |", "|---|---|---|---|---|---|"]
    for i, (key, hit, entries, stats, trace) in enumerate(steps, 1):
        contents = ", ".join(e["key"] for e in entries if e["in_use"])
        event = next((l[len("ADAPTIVE: "):] for l in trace if l.startswith("ADAPTIVE")), "")
        rows.append(f"| {i} | {key} | {result(hit, trace)} | {stats['policy']} | {contents} | {event} |")
    return "\n".join(rows) + footer(steps)


def main():
    seq = " ".join(TEXTBOOK)
    parts = [
        "# Frame-by-frame traces\n",
        "Generated by `python trace_tables.py` from the real C engine: after every request the C snapshot "
        "and trace are read, so these tables always match the code. Each row shows the state **after** that "
        "request. A request is a lookup; on a miss the key is loaded into the cache (evicting one entry if full).\n",
        "**How to read:**\n"
        "- **HIT**: the key was already cached.\n"
        "- **MISS**: the key was not cached and had to be loaded.\n"
        "- **Evicted**: the entry thrown out to make room.\n"
        "- **f**: LFU frequency (how many times the key was used).\n"
        "- **t**: LFU last-use time (a counter; the smaller value is older, which breaks ties).\n"
        "- **r**: Second Chance reference bit.\n"
        "- **Hand**: the frame the clock pointer will inspect next.\n",
        f"## 1. LRU: textbook reference string, 3 frames\n\nSequence: `{seq}`\n", lru_table(TEXTBOOK, 3),
        f"## 2. LFU: same string, 3 frames\n\nSequence: `{seq}`\n", lfu_table(TEXTBOOK, 3),
        f"## 3. Second Chance (Clock): same string, 3 frames\n\nSequence: `{seq}`\n", sc_table(TEXTBOOK, 3),
        "## 4. Second Chance: every bit set (full sweep and wraparound)\n\nSequence: `A B C D B E`\n",
        sc_table("A B C D B E".split(), 3),
        "## 5. LFU vs LFU + aging: why aging helps\n\nSequence: `A A A B C D`, 3 frames. "
        "Standard LFU keeps A because of its old count:\n", lfu_table("A A A B C D".split(), 3),
        "\nWith aging every 4 lookups, A's count is halved before B arrives, so stale A is evicted instead:\n",
        lfu_table("A A A B C D".split(), 3, aging=4),
        "## 6. Adaptive (fixed interval): switching LRU → LFU\n\n"
        "Sequence: `H H X1 X2 H X3 X4 H X5 X6 H X7 H X8`, 2 frames, window = interval = 12. "
        "H is a hot key; the X keys are used once. At request 12 the engine replays the last 12 requests "
        "into empty LRU, LFU and Second Chance caches and switches to the best one.\n",
        adaptive_table("H H X1 X2 H X3 X4 H X5 X6 H X7 H X8".split(), 2, 12, 12, False),
        "## 7. Adaptive (dynamic interval): the schedule backs off while stable\n\n"
        "Sequence: `A B A B …` (40 requests), 2 frames, base interval 6. Every evaluation keeps LRU, so "
        "the next check is pushed further away (6, 12, 24 …).\n",
        adaptive_table(["A", "B"] * 20, 2, 6, 6, True),
    ]
    with open("docs/FRAME_TRACES.md", "w", encoding="utf-8") as f:
        f.write("\n".join(parts) + "\n")
    print("wrote docs/FRAME_TRACES.md")


if __name__ == "__main__":
    main()
