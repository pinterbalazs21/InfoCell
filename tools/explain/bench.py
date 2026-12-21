import argparse
import concurrent.futures
import json
import os
import subprocess
import time
from collections import Counter

if __package__:
    from .arc_splits import ROOT, split
else:
    from arc_splits import ROOT, split

CLI = os.environ.get("INFOCELL_CLI", str(ROOT / "build" / "Release" / "bin" / "infocell-cli.exe"))


def run(folder, part, extra):
    out = subprocess.run([CLI, "loop", "-d", str(folder), "-i", *part, *extra], check=True, capture_output=True, text=True)
    rows = [json.loads(l) for l in out.stdout.splitlines() if l.startswith("{")]
    rows = [r for r in rows if "task" in r]
    if Counter(r["task"] for r in rows) != Counter(part):
        raise RuntimeError("incomplete batch")
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["dev", "sealed", "arc1", "official"])
    ap.add_argument("--tag", default="run")
    ap.add_argument("--workers", type=int, default=14)
    ap.add_argument("--chunk", type=int, default=3)
    ap.add_argument("extra", nargs="*")
    a = ap.parse_args()
    ids, folder = split(a.mode)
    parts = [ids[i : i + a.chunk] for i in range(0, len(ids), a.chunk)]
    t0 = time.time()
    rows = []
    with concurrent.futures.ThreadPoolExecutor(a.workers) as ex:
        for r in ex.map(lambda p: run(folder, p, a.extra), parts):
            rows.extend(r)
    c = Counter(r["test"] for r in rows)
    top1 = sum(r.get("top1") == "correct" for r in rows)
    summary = {"mode": a.mode, "tag": a.tag, "n": len(rows), "pass2": c["correct"], "top1": top1, "wrong": c["wrong"],
               "abstain": c["abstain"], "none": c["none"], "sec": round(time.time() - t0, 1),
               "cpu_ms": sum(r.get("ms", 0) for r in rows)}
    print(json.dumps(summary))
    with open(ROOT / "build" / "explain-bench.log", "a") as f:
        f.write(json.dumps(summary) + "\n")
    if a.mode in ("dev", "arc1"):
        (ROOT / "build" / f"explain-{a.mode}-{a.tag}.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows))


if __name__ == "__main__":
    main()
