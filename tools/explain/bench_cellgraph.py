import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import statistics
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
        return [json.loads(line)["task"] for line in DEV_BASE.read_text().splitlines() if line.strip()], ARC2 / "training"
    if mode == "sealed":
        old = set(ids_in(ARC1))
        new = [t for t in ids_in(ARC2 / "training") if t not in old]
        new.sort(key=lambda t: hashlib.sha256(f"arc2-holdout:{t}".encode()).hexdigest())
        assert len(new) == 609
        return new[:200], ARC2 / "training"
    if mode == "holdout":
        used = set(split("dev")[0]) | set(split("sealed")[0]) | set(ids_in(ARC1))
        ids = [t for t in ids_in(ARC2 / "training") if t not in used]
        assert len(ids) == 134
        return ids, ARC2 / "training"
    if mode == "arc1":
        return ids_in(ARC1), ARC1
    if mode == "arc2":
        return ids_in(ARC2 / "training"), ARC2 / "training"
    if mode == "official":
        seen = set(re.findall(r"ARC-2 evaluation ([a-f0-9]{8}) ", (ROOT / "notes.txt").read_text()))
        ids = [t for t in ids_in(ARC2 / "evaluation") if t not in seen]
        assert len(ids) == 119
        return ids, ARC2 / "evaluation"
    raise ValueError(mode)


def run_batch(folder, part, arm, budget, matched=False):
    out = subprocess.run(
        [CLI, "cellgraph", "--solve", "-d", str(folder), "--arm", arm, "--budget", str(budget), *(["--matched-maps"] if matched else []), "-i", *part],
        check=True,
        capture_output=True,
        text=True,
    )
    rows = [json.loads(line) for line in out.stdout.splitlines() if line.startswith("{")]
    rows = [r for r in rows if "task" in r]
    if Counter(r["task"] for r in rows) != Counter(part):
        raise RuntimeError(f"incomplete batch: got {len(rows)} != {len(part)}: {out.stderr}")
    return rows


def explained(rows):
    values = [1 - r["best_error"] / r["start_error"] for r in rows if r["test"] != "correct" and r.get("start_error", 0) > 0]
    return round(statistics.median(values), 3) if values else 0.0


def run_arm(mode, arm, budget, workers, chunk, matched=False):
    ids, folder = split(mode)
    parts = [ids[i : i + chunk] for i in range(0, len(ids), chunk)]
    t0 = time.time()
    rows = []
    with concurrent.futures.ThreadPoolExecutor(workers) as ex:
        for r in ex.map(lambda p: run_batch(folder, p, arm, budget, matched), parts):
            rows.extend(r)
    c = Counter(r["test"] for r in rows)
    top1 = sum(r.get("top1") == "correct" for r in rows)
    solved_costs = [r["mdl_cost"] for r in rows if r["test"] == "correct" and "mdl_cost" in r]
    summary = {
        "mode": mode,
        "arm": arm,
        "budget": budget,
        "matched_maps": matched,
        "n": len(rows),
        "pass2": c["correct"],
        "top1": top1,
        "wrong": c["wrong"],
        "none": c["none"],
        "errors": c["error"],
        **{k: sum(r.get(k, 0) for r in rows) for k in (
            "vm_ticks", "producer_attempts", "replays", "lopo_states", "lopo_candidates",
            "lopo_top1", "lopo_pass2", "lopo_coverage", "budget_exhausted",
            "page_detaches", "parse_us", "select_us", "branch_us", "hash_us", "replay_us"
        )},
        "size": dict(Counter(r["size"] for r in rows if "size" in r)),
        "median_explained": explained(rows),
        "candidates": sum(r.get("candidates_generated", 0) for r in rows),
        "states": sum(r.get("states_expanded", 0) for r in rows),
        "bindings_consumed": sum(r.get("bindings_consumed", 0) for r in rows),
        "solved_bindings": sum(r.get("solved_bindings", 0) for r in rows),
        "peak_cells": max((r.get("peak_arena_cells", 0) for r in rows), default=0),
        "mean_mdl_cost": round(sum(solved_costs) / len(solved_costs), 2) if solved_costs else 0.0,
        "sec": round(time.time() - t0, 2),
        "cpu_ms": sum(r.get("ms", 0) for r in rows),
    }
    baseline = ROOT / "build" / "explain-dev-ci_wave3.jsonl"
    if mode == "dev" and baseline.exists():
        misses = [json.loads(line) for line in baseline.read_text().splitlines() if line.strip()]
        def changes_shape(task):
            pairs = json.loads((folder / f"{task}.json").read_text())["train"]
            def shape(grid):
                return len(grid), len(grid[0])
            return any(shape(p["input"]) != shape(p["output"]) for p in pairs)
        subset = {r["task"] for r in misses if r["test"] == "none" and changes_shape(r["task"])}
        selected = [r for r in rows if r["task"] in subset]
        summary["dimension_misses"] = dict(Counter(r["test"] for r in selected))
        loop_solved = {r["task"] for r in misses if r["test"] == "correct"}
        cg_solved = {r["task"] for r in rows if r["test"] == "correct"}
        summary["loop_vs_cg"] = {
            "loop_solved": len(loop_solved),
            "cg_solved": len(cg_solved),
            "shared": len(loop_solved & cg_solved),
            "cg_exclusive": len(cg_solved - loop_solved),
            "union": len(loop_solved | cg_solved),
        }
    print(json.dumps(summary), flush=True)
    if mode in ("dev", "arc1"):
        (ROOT / "build" / f"cellgraph-{mode}-arm{arm}{'-matched' if matched else ''}.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows))
    return summary


def run_depth(arm, workers, per_depth, seeds):
    def one(seed):
        out = subprocess.run([CLI, "cellgraph", "--recovery", str(per_depth), "--split", "depth", "-d", str(ARC1), "--arm", arm, "--seed", str(seed)], check=True, capture_output=True, text=True)
        return [json.loads(line) for line in out.stdout.splitlines() if line.startswith("{")][:-1]

    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(workers) as ex:
        rows = [r for part in ex.map(one, range(1, seeds + 1)) for r in part]
    summary = {"mode": "depth", "arm": arm, "sec": round(time.time() - t0, 2), "cpu_ms": sum(r["ms"] for r in rows)}
    for depth in sorted({r["family"] for r in rows}):
        summary[depth] = dict(Counter(r["test"] for r in rows if r["family"] == depth))
    print(json.dumps(summary), flush=True)
    (ROOT / "build" / f"cellgraph-depth-arm{arm}.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows))
    return summary


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["dev", "sealed", "holdout", "arc1", "arc2", "official", "depth"])
    ap.add_argument("--arms", nargs="+", default=["A", "B", "C", "D"])
    ap.add_argument("--budget", type=int, default=64)
    ap.add_argument("--workers", type=int, default=14)
    ap.add_argument("--chunk", type=int, default=8)
    ap.add_argument("--matched-maps", action="store_true")
    a = ap.parse_args()
    for arm in a.arms:
        if a.mode == "depth":
            run_depth(arm, a.workers, 5, 28)
            continue
        run_arm(a.mode, arm, a.budget, a.workers, a.chunk, a.matched_maps)


if __name__ == "__main__":
    main()
