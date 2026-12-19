"""
diagrams.py - draws the report's architecture and algorithm diagrams with matplotlib.
Run from the project folder:  python report/diagrams.py   ->  report/figures/*.png
"""
import math
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import FancyArrowPatch, FancyBboxPatch, Circle  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs", "figures")
BLUE, ORANGE, CYAN, VIOLET, GREY, GREEN, RED, AMBER = "#4c8dff", "#f0883e", "#2fbfc9", "#a371f7", "#e9ecf1", "#3fb950", "#f85149", "#d29922"


def canvas(w, h):
    fig, ax = plt.subplots(figsize=(w, h))
    ax.set_xlim(0, w * 10)
    ax.set_ylim(0, h * 10)
    ax.axis("off")
    return fig, ax


def box(ax, x, y, w, h, text, color=GREY, size=9, bold=False, edge="#5b6472", text_color="#111"):
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0.4,rounding_size=1.2", fc=color, ec=edge, lw=1))
    ax.text(x + w / 2, y + h / 2, text, ha="center", va="center", fontsize=size, color=text_color,
            fontweight="bold" if bold else "normal", wrap=True)


def arrow(ax, x1, y1, x2, y2, text=None, both=False, color="#444"):
    ax.add_patch(FancyArrowPatch((x1, y1), (x2, y2), arrowstyle="<->" if both else "->", mutation_scale=12, color=color, lw=1.2))
    if text:
        ax.text((x1 + x2) / 2 + 1, (y1 + y2) / 2, text, fontsize=7.5, color="#333")


def save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    fig.tight_layout()
    fig.savefig(os.path.join(OUT, name), dpi=170)
    plt.close(fig)


def architecture():
    fig, ax = canvas(10, 7.2)
    box(ax, 4, 60, 42, 8, "Browser dashboard (static/: HTML, CSS, JS, Chart.js)\nSimulator Â· Benchmark Â· API demo", "#dbe7ff", bold=True)
    box(ax, 54, 60, 42, 8, "Other Python applications\n(examples/flask_api_cache_example.py)", "#dbe7ff", bold=True)
    box(ax, 4, 45, 42, 8, "Flask backend (app.py)\nJSON endpoints, workloads.py, benchmark.py", "#e5f6ea", bold=True)
    box(ax, 30, 31, 40, 7, "cache_engine.py: thin ctypes wrapper\n(argtypes / Structure mirrors)", "#fff1dc", bold=True)
    arrow(ax, 25, 59.5, 25, 53.5, " fetch() / JSON")
    arrow(ax, 75, 59.5, 58, 38.5, " import")
    arrow(ax, 25, 44.5, 40, 38.5, " Python calls")
    arrow(ax, 50, 30.5, 50, 25.5, " ctypes calls into cache_engine.dll / .so")
    ax.add_patch(FancyBboxPatch((3, 1), 94, 23, boxstyle="round,pad=0.4,rounding_size=1.5", fc="#f7f8fa", ec="#5b6472", lw=1.2))
    ax.text(5, 21.5, "C core (core/)", fontsize=9, fontweight="bold")
    box(ax, 6, 12, 26, 6, "cache.c\npublic API Â· TTL Â· stats Â· trace", "#ffffff", size=8)
    box(ax, 37, 12, 26, 6, "adaptive.c\nwindow Â· replay Â· schedule Â· migration", "#ffffff", size=8)
    box(ax, 68, 12, 26, 6, "hashtable.c\ndjb2 Â· separate chaining", "#ffffff", size=8)
    box(ax, 6, 3, 26, 6, "lru.c\nhash table + doubly linked list", "#dbe7ff", size=8)
    box(ax, 37, 3, 26, 6, "lfu.c\nentry array Â· counters Â· aging", "#ffe6d3", size=8)
    box(ax, 68, 3, 26, 6, "second_chance.c\ncircular array Â· ref bits Â· hand", "#d5f4f6", size=8)
    save(fig, "architecture.png")


def lru_structure():
    fig, ax = canvas(10, 4.6)
    ax.text(2, 42, "Hash table (2 Ã— capacity buckets): key â†’ node pointer", fontsize=9, fontweight="bold")
    buckets = [("0", "C"), ("1", "D"), ("2", "E"), ("3", ""), ("4", ""), ("5", ""), ("6", "A"), ("7", "")]
    for i, (b, k) in enumerate(buckets):
        box(ax, 2 + i * 12, 31, 10, 6, f"[{b}] {k}" if k else f"[{b}]", "#ffffff" if k else "#f2f3f5", size=8)
    ax.text(2, 22, "Doubly linked list (head side = most recently used)", fontsize=9, fontweight="bold")
    nodes = ["head", "E", "A", "D", "C", "tail"]
    for i, k in enumerate(nodes):
        sentinel = k in ("head", "tail")
        box(ax, 2 + i * 16.5, 7, 11, 9, k, "#f2f3f5" if sentinel else ("#dbe7ff" if k == "E" else "#ffffff"),
            size=10, bold=not sentinel, edge=AMBER if k == "C" else "#5b6472")
        if i < len(nodes) - 1:
            arrow(ax, 13.5 + i * 16.5, 11.5, 18 + i * 16.5, 11.5, both=True)
    ax.text(20.5, 17.5, "MRU", fontsize=8, color=GREEN, fontweight="bold", ha="center")
    ax.text(70, 17.5, "LRU (next victim)", fontsize=8, color=AMBER, fontweight="bold", ha="center")
    for i, k in [(0, "C"), (1, "D"), (2, "E"), (6, "A")]:
        target = 2 + nodes.index(k) * 16.5 + 5.5
        arrow(ax, 7 + i * 12, 30.5, target, 16.5, color="#9aa3b1")
    save(fig, "lru_structure.png")


def clock():
    fig, ax = canvas(6.4, 5.4)
    cx, cy, r = 32, 27, 17
    ax.add_patch(Circle((cx, cy), r, fill=False, ls="--", ec="#9aa3b1"))
    slots = [("D", 1), ("B", 0), ("C", 1), ("F", 0), ("A", 1)]
    for i, (k, bit) in enumerate(slots):
        a = math.radians(90 - 360 * i / len(slots))
        x, y = cx + r * math.cos(a), cy + r * math.sin(a)
        box(ax, x - 5, y - 4, 10, 8, f"slot {i}\n{k}  ref={bit}", "#e5f6ea" if bit else "#ffffff", size=8,
            edge=AMBER if i == 1 else "#5b6472")
    a = math.radians(90 - 360 * 1 / len(slots))
    arrow(ax, cx, cy, cx + (r - 6) * math.cos(a), cy + (r - 6) * math.sin(a), color=BLUE)
    ax.text(cx, cy - 4, "hand", ha="center", fontsize=8, color=BLUE)
    ax.text(2, 2, "ref=1: clear to 0 and move on (second chance)\nref=0: evict here, insert new key with ref=1",
            fontsize=8)
    save(fig, "clock.png")


def request_flow():
    fig, ax = canvas(10, 6.2)
    box(ax, 38, 53, 24, 6, "cache_access(key)", "#dbe7ff", bold=True)
    box(ax, 38, 42, 24, 6, "hash lookup\nkey found?", "#ffffff")
    box(ax, 6, 31, 24, 6, "expired?\n(now â‰¥ expire_at)", "#ffffff")
    box(ax, 6, 19, 24, 6, "HIT: update recency /\nfrequency / ref bit", "#e5f6ea")
    box(ax, 38, 31, 24, 6, "MISS (expired entry is\nremoved and counted)", "#fde3e1")
    box(ax, 38, 19, 24, 6, "cache full?", "#ffffff")
    box(ax, 70, 19, 26, 6, "evict victim (policy rule)\nfree value + hash node", "#fbecd0")
    box(ax, 38, 6, 24, 6, "insert new entry\n(expire_at = now + TTL)", "#dbe7ff")
    arrow(ax, 50, 52.5, 50, 48.5)
    arrow(ax, 38, 45, 18, 37.5, "yes")
    arrow(ax, 50, 41.5, 50, 37.5, "no")
    arrow(ax, 18, 30.5, 18, 25.5, "no")
    arrow(ax, 30, 34, 37.5, 34, "yes")
    arrow(ax, 50, 30.5, 50, 25.5)
    arrow(ax, 62, 22, 69.5, 22, "yes")
    arrow(ax, 50, 18.5, 50, 12.5, "no")
    arrow(ax, 83, 18.5, 62, 10, "")
    save(fig, "request_flow.png")


def adaptive_flow():
    fig, ax = canvas(10, 7.6)
    box(ax, 36, 67, 28, 6, "request (cache_get)", "#dbe7ff", bold=True)
    box(ax, 36, 57, 28, 6, "write key into ring-buffer window\nsince_eval++", "#ffffff")
    box(ax, 36, 46, 28, 7, "since_eval â‰¥ current_interval ?\n(dynamic: or live hit rate dropped\n> threshold below last period)", "#ffffff", size=8)
    box(ax, 70, 47, 26, 5, "no: serve request normally", "#f2f3f5", size=8)
    box(ax, 36, 35, 28, 7, "replay window into 3 empty caches\nLRU Â· LFU Â· Second Chance\nâ†’ 3 hit rates", "#fff1dc", size=8)
    box(ax, 36, 24, 28, 7, "best âˆ’ current > threshold ?", "#ffffff")
    box(ax, 4, 13, 28, 7, "switch: migrate entries\n(least valuable first, keep\nvalues and expiry)", "#e5f6ea", size=8)
    box(ax, 68, 13, 28, 7, "keep current policy\n(ties / small gains)", "#f2f3f5", size=8)
    box(ax, 4, 1, 40, 7, "dynamic: interval = base\n(re-check soon after a change)", "#ede5fe", size=8)
    box(ax, 56, 1, 40, 7, "dynamic: interval Ã— 2, max 8 Ã— base\n(stable â†’ check less often)", "#ede5fe", size=8)
    arrow(ax, 50, 66.5, 50, 63.5)
    arrow(ax, 50, 56.5, 50, 53.5)
    arrow(ax, 64, 49.5, 69.5, 49.5)
    arrow(ax, 50, 45.5, 50, 42.5, "yes")
    arrow(ax, 50, 34.5, 50, 31.5)
    arrow(ax, 36, 27, 18, 20.5, "yes")
    arrow(ax, 64, 27, 82, 20.5, "no")
    arrow(ax, 18, 12.5, 18, 8.5)
    arrow(ax, 82, 12.5, 76, 8.5)
    save(fig, "adaptive_flow.png")


if __name__ == "__main__":
    architecture()
    lru_structure()
    clock()
    request_flow()
    adaptive_flow()
    print("diagrams written to", OUT)
