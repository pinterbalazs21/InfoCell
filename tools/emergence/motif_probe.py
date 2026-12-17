import argparse
import json
import subprocess
import tempfile
from collections import Counter
from pathlib import Path


OFFSETS = ((0, 0), (-1, 0), (0, -1), (1, 0), (0, 1),
           (-1, -1), (1, -1), (1, 1), (-1, 1))


def patches(grid):
    h, w = len(grid), len(grid[0])
    for y in range(h):
        for x in range(w):
            yield tuple(grid[y + dy][x + dx] if 0 <= x + dx < w and 0 <= y + dy < h else -1
                        for dx, dy in OFFSETS)


def encode(patch, footprint, relative):
    values = tuple(patch[i] for i in footprint)
    if not relative:
        return values
    roles = {-1: -1}
    return tuple(roles.setdefault(c, len(roles)) for c in values)


def fit(rows, footprint, relative):
    rules = {}
    unchanged = set()
    for pair, patch, target in rows:
        key = encode(patch, footprint, relative)
        if target == patch[0]:
            if key in rules:
                return None
            unchanged.add(key)
            continue
        if key in unchanged:
            return None
        actions = {i for i in footprint if patch[i] == target}
        actions.add(9 + target)
        if key in rules:
            allowed, support = rules[key]
            allowed.intersection_update(actions)
            if not allowed:
                return None
            support.add(pair)
        else:
            rules[key] = (actions, {pair})
    if not rules:
        return None
    return rules


def learn(train, relative, minimize):
    if any(len(p["input"]) != len(p["output"]) or len(p["input"][0]) != len(p["output"][0])
           for p in train):
        return None
    rows = [(i, patch, target) for i, p in enumerate(train)
            for patch, target in zip(patches(p["input"]), (c for row in p["output"] for c in row))]
    footprint = tuple(range(len(OFFSETS)))
    rules = fit(rows, footprint, relative)
    if rules is None:
        return None
    if minimize:
        while len(footprint) > 1:
            choices = []
            for i in footprint[1:]:
                subset = tuple(j for j in footprint if j != i)
                trial = fit(rows, subset, relative)
                if trial is not None:
                    singles = sum(len(support) < 2 for _, support in trial.values())
                    choices.append(((singles, len(trial), -i), subset, trial))
            if not choices:
                break
            _, footprint, rules = min(choices, key=lambda item: item[0])
    if any(len(support) < 2 for _, support in rules.values()):
        return None
    return footprint, {key: min(actions) for key, (actions, _) in rules.items()}


def predict(model, grid, relative):
    footprint, rules = model
    result = []
    for patch in patches(grid):
        action = rules.get(encode(patch, footprint, relative), 0)
        result.append(patch[action] if action < 9 else action - 9)
    w = len(grid[0])
    return [result[i:i + w] for i in range(0, len(result), w)]


def learn_partial(train):
    shapes = [(0, 1, 3), (0, 2, 4), (0, 1, 2, 3, 4), (0, 5, 6, 7, 8), tuple(range(9))]
    best = None
    best_score = 0
    for footprint in shapes:
        groups = {}
        for pair, p in enumerate(train):
            targets = (c for row in p["output"] for c in row)
            for patch, target in zip(patches(p["input"]), targets):
                key = encode(patch, footprint, True)
                actions = {i for i in footprint if patch[i] == target}
                actions.add(9 + target)
                if target == patch[0]:
                    actions.clear()
                if key not in groups:
                    groups[key] = (set(actions), set(), 0)
                common, support, n = groups[key]
                common.intersection_update(actions)
                support.add(pair)
                groups[key] = common, support, n + 1
        rules = {}
        gain = 0
        for key, (common, support, n) in groups.items():
            if common and len(support) >= 2:
                rules[key] = min(common)
                gain += n - 1
        if gain > best_score:
            best_score, best = gain, (footprint, rules)
    return best


def partial_audit(records, directory, staged):
    counts = Counter()
    for rec in records:
        if rec["candidates"]:
            continue
        task = json.loads((directory / (rec["task"] + ".json")).read_text())
        pairs = task["train"]
        if len(pairs) < 3 or any(len(p["input"]) != len(p["output"]) or
                                 len(p["input"][0]) != len(p["output"][0]) for p in pairs):
            continue
        counts["eligible"] += 1
        improved, harmful = 0, 0
        for i, p in enumerate(pairs):
            model = learn_partial(pairs[:i] + pairs[i + 1:])
            if model is None:
                continue
            pred = predict(model, p["input"], True)
            for raw, out, expected in zip(p["input"], pred, p["output"]):
                for a, b, t in zip(raw, out, expected):
                    if a != b:
                        improved += b == t
                        harmful += b != t
        if improved and not harmful:
            counts["clean_progress"] += 1
            if staged:
                model = learn_partial(pairs)
                if model is not None:
                    transformed = {split: [dict(p, input=predict(model, p["input"], True)) for p in task[split]]
                                   for split in ("train", "test")}
                    (staged / (rec["task"] + ".json")).write_text(json.dumps(transformed))
        elif harmful:
            counts["made_incorrect_edits"] += 1
        else:
            counts["no_edits"] += 1
    return counts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("dev_audit", type=Path)
    parser.add_argument("training_dir", type=Path)
    parser.add_argument("--finish-with", type=Path)
    args = parser.parse_args()
    records = [json.loads(line) for line in args.dev_audit.read_text().splitlines() if line.strip()]
    for relative in (False, True):
        for minimize in (False, True):
            counts = Counter()
            for rec in records:
                task = json.loads((args.training_dir / (rec["task"] + ".json")).read_text())
                model = learn(task["train"], relative, minimize)
                if model is None:
                    continue
                counts["fits"] += 1
                correct = all(predict(model, p["input"], relative) == p["output"] for p in task["test"])
                counts["correct" if correct else "wrong"] += 1
                if correct and rec["test"] != "correct":
                    counts["new"] += 1
                if not correct and rec["test"] == "none":
                    counts["wrong_on_empty_pool"] += 1
            print("relative", relative, "minimize", minimize, "tasks", len(records), dict(counts))
    with tempfile.TemporaryDirectory() as work:
        staged = Path(work) if args.finish_with else None
        print("partial leave-one-demonstration-out", dict(partial_audit(records, args.training_dir, staged)), flush=True)
        if staged:
            result = subprocess.run([args.finish_with.resolve(), "loop", "-d", staged, "--dump-pool-hit"],
                                    check=True, capture_output=True, text=True)
            rows = [json.loads(line) for line in result.stdout.splitlines() if line.startswith("{")]
            rows = [r for r in rows if "task" in r]
            if {r["task"] for r in rows} != {p.stem for p in staged.glob("*.json")} or any("error" in r for r in rows):
                raise RuntimeError("Incomplete finisher results")
            print("after partial motif edits", dict(Counter(r["test"] for r in rows)))


if __name__ == "__main__":
    main()
