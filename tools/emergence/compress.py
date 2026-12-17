"""Library learning by compression over the programs found by tasks.py.

An abstraction is a subtree of a program, with one of its subtrees (all occurrences) made a parameter X, or none.
Repeatedly take the abstraction used by the most tasks (at least two) that still shortens the corpus, then rewrite the corpus with it.
Input: tasks.py logs. Output: library.json for tasks.py --lib.
"""

import argparse
import json


def canon(t):
    if t[0] in ("leaf", "var"): return t
    k = [canon(a) for a in t[1:]]
    if t[0] in ("|", "&"): k.sort(key=json.dumps)
    return [t[0]] + k


def size(t): return 1 if t[0] in ("leaf", "var") else 1 + sum(size(a) for a in t[1:])


def nvars(t): return 1 if t[0] == "var" else 0 if t[0] == "leaf" else sum(nvars(a) for a in t[1:])


def subtrees(t):
    yield t
    if t[0] not in ("leaf", "var"):
        for a in t[1:]: yield from subtrees(a)


def replace(t, s, r):
    if t == s: return r
    if t[0] in ("leaf", "var"): return t
    return [t[0]] + [replace(a, s, r) for a in t[1:]]


def match(p, t, b):
    if p[0] == "var":
        if "X" in b: return b["X"] == t
        b["X"] = t
        return True
    if p[0] != t[0] or len(p) != len(t): return False
    if p[0] == "leaf": return p == t
    return all(match(x, y, b) for x, y in zip(p[1:], t[1:]))


def rewrite(t, name, body):
    b = {}
    if match(body, t, b): return [name, rewrite(b["X"], name, body)] if "X" in b else ["leaf", name]
    if t[0] in ("leaf", "var"): return t
    return [t[0]] + [rewrite(a, name, body) for a in t[1:]]


def candidates(t):
    for s in subtrees(t):
        if s[0] in ("leaf", "var"): continue
        yield s
        seen = []
        for x in subtrees(s):
            if x is s or x in seen: continue
            seen.append(x)
            yield replace(s, x, ["var", "X"])


def uses(body, t):
    if match(body, t, {}): return 1
    if t[0] in ("leaf", "var"): return 0
    return sum(uses(body, a) for a in t[1:])


def compress(corpus, max_lib, lib=None):
    lib = list(lib or [])
    while len(lib) < max_lib:
        cand = {}
        for task, t in corpus.items():
            for c in candidates(t):
                cand.setdefault(json.dumps(c), set()).add(task)
        best = None
        for key, tasks in cand.items():
            if len(tasks) < 2: continue
            body = json.loads(key)
            real = size(body) - nvars(body)
            if real < 2: continue
            n = sum(uses(body, t) for t in corpus.values())
            gain = n * (real - 1) - size(body)
            if gain > 0 and (best is None or (len(tasks), gain) > (len(best[2]), best[0])): best = (gain, body, sorted(tasks))
        if not best: break
        gain, body, tasks = best
        name = f"L{len(lib) + 1}"
        lib.append({"name": name, "params": ["X"] if nvars(body) else [], "body": body, "gain": gain, "tasks": tasks})
        corpus = {k: canon(rewrite(t, name, body)) for k, t in corpus.items()}
    return lib, corpus


def text(t):
    if t[0] == "leaf": return t[1]
    if t[0] == "var": return t[1]
    if t[0] in ("|", "&", "-"): return f"({text(t[1])} {t[0]} {text(t[2])})"
    return f"{t[0]}({', '.join(text(a) for a in t[1:])})"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--out", default="library.json")
    ap.add_argument("--max", type=int, default=12)
    ap.add_argument("--lib")
    args = ap.parse_args()
    base = json.load(open(args.lib)) if args.lib else []
    corpus = {}
    for path in args.logs:
        for line in open(path):
            if not line.startswith("{"): continue
            r = json.loads(line)
            if "tree" in r: corpus[r["task"]] = canon(r["tree"])
    before = sum(size(t) for t in corpus.values())
    lib, rest = compress(corpus, len(base) + args.max, base)
    after = sum(size(t) for t in rest.values()) + sum(size(a["body"]) for a in lib[len(base):])
    for a in lib: a["text"] = text(a["body"])
    json.dump(lib, open(args.out, "w"), indent=1)
    print(f"{len(corpus)} programs, {before} -> {after} nodes")
    for a in lib: print(a["name"], a["text"], "gain", a["gain"], a["tasks"])


if __name__ == "__main__":
    main()
