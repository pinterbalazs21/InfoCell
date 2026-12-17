import json, sys
from pathlib import Path

ARC2 = Path(__file__).resolve().parents[2].parent / "ARC-AGI-2" / "data" / "training"
SYM = ".123456789"

def render(g):
    return ["".join(SYM[c] for c in row) for row in g]

def show(tid, pairs=3):
    t = json.loads((ARC2 / f"{tid}.json").read_text())
    print(f"=== {tid}  train={len(t['train'])}")
    for p in t["train"][:pairs]:
        a, b = render(p["input"]), render(p["output"])
        h = max(len(a), len(b))
        wa = len(a[0])
        for i in range(h):
            print((a[i] if i < len(a) else " " * wa) + "   " + (b[i] if i < len(b) else ""))
        print()
    ti = t["test"][0]["input"]
    print("test in", len(ti), "x", len(ti[0]))

if __name__ == "__main__":
    for tid in sys.argv[1:]:
        show(tid)
