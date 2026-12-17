import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import subprocess
import time
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CLI = os.environ.get("INFOCELL_CLI", str(ROOT / "build" / "Release" / "bin" / "infocell-cli.exe"))
ARC1 = ROOT.parent / "ARC-AGI" / "data" / "training"
ARC2 = ROOT.parent / "ARC-AGI-2" / "data"
DEV_BASE = ROOT / "build" / "arc2-relations-dev.jsonl"


def ids_in(folder):
    return sorted(f[:-5] for f in os.listdir(folder) if f.endswith(".json"))


def split(mode):
    if mode == "dev":
        return [json.loads(l)["task"] for l in DEV_BASE.read_text().splitlines() if l.strip()], ARC2 / "training"
    if mode == "sealed":
        old = set(ids_in(ARC1))
        new = [t for t in ids_in(ARC2 / "training") if t not in old]
        new.sort(key=lambda t: hashlib.sha256(f"arc2-holdout:{t}".encode()).hexdigest())
        assert len(new) == 609
        return new[:200], ARC2 / "training"
    if mode == "arc1":
        return ids_in(ARC1), ARC1
    if mode == "official":
        seen = set(re.findall(r"ARC-2 evaluation ([a-f0-9]{8}) ", (ROOT / "notes.txt").read_text()))
        ids = [t for t in ids_in(ARC2 / "evaluation") if t not in seen]
        assert len(ids) == 119
        return ids, ARC2 / "evaluation"
    raise ValueError(mode)


def run(folder, part, extra):
    out = subprocess.run([CLI, "loop", "-d", str(folder), "-i", *part, *extra], capture_output=True, text=True)
    rows = [json.loads(l) for l in out.stdout.splitlines() if l.startswith("{")]
    rows = [r for r in rows if "task" in r]
    if len(rows) != len(part):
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
