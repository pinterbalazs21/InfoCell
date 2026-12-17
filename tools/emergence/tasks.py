"""Search whole-task programs from the training outputs alone.

Program shape (general, no ARC rule in it):
  for each piece of WHERE(input):  piece.color := TABLE[KEY(piece)]   (or the piece stays)
WHERE  set expression over the input, from the primitives and the emerged library
       (H, C, V, I, grid edge, grow = the emerged closure fix(S0, X -> X | (A & N(X)))).
pieces the connected parts of WHERE: grow from each of its pixels inside WHERE, over N or a library neighbourhood.
grow_U fix(S0, X -> X | (A & U(X))) for a spreading operator U, library operators included.
KEY    number expression over a piece: |S| of emerged set operators, + - * div mod.
TABLE  std::Map key -> color learned from the training pairs; a key not in it keeps the piece.
       Every entry must be seen in two training pairs, so a table cannot just list the answers.
Ranked by description length: |WHERE| + |KEY| + 2 * table entries. Test outputs only score the result.
LIBRARY abstractions found by compress.py in earlier programs, loaded with --lib.
"""

import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import emerge as m


def flat(x): return [v for r in x for v in r]


def grow(g, s0, a, nb=None):
    s = s0
    while True:
        t = s | (a & (nb(g, s) if nb else g.N(s)))
        if t == s: return s
        s = t


def interior(g, s):
    v = s & g.up(s) & g.down(s)
    return v & g.left(s) & g.right(s)


def edge(g): return g.all & ~interior(g, g.all)


def pieces(g, s, nb="N"):
    f = None if nb == "N" else UN[nb]
    out = []
    x = s
    while x:
        b = x & -x
        p = grow(g, b, s, f)
        out.append(p)
        x &= ~p
    return out


# library: what emerged so far, as operators
def lib_H(g, s): return g.left(s) | g.right(s)
def lib_C(g, s): return lib_H(g, g.up(s) | g.down(s))
def lib_V(g, s): return s & g.up(s) & g.down(s)
def lib_I(g, s): return lib_V(g, s) & g.left(s) & g.right(s)


UN = {"up": lambda g, s: g.up(s), "down": lambda g, s: g.down(s), "left": lambda g, s: g.left(s), "right": lambda g, s: g.right(s),
      "N": lambda g, s: g.N(s), "~": lambda g, s: g.all & ~s, "H": lib_H, "C": lib_C, "V": lib_V, "I": lib_I}
BASE_UN = set(UN)
BIN = {"|": lambda g, a, b: a | b, "&": lambda g, a, b: a & b, "-": lambda g, a, b: a & ~b, "grow": grow}
SPREAD = ["up", "down", "left", "right", "H", "C"]
PIECE_NB = ["N"]


def add_grows(names):
    for u in names:
        BIN["grow_" + u] = (lambda f: lambda g, a, b: grow(g, a, b, f))(UN[u])


add_grows(SPREAD)


class X:
    __slots__ = ("op", "args", "size", "vals")

    def __init__(s, op, args, size, vals): s.op, s.args, s.size, s.vals = op, args, size, vals

    def text(s):
        if s.op == "leaf": return s.args[0]
        if s.op in ("|", "&", "-"): return f"({s.args[0].text()} {s.op} {s.args[1].text()})"
        return f"{s.op}({', '.join(a.text() for a in s.args)})"

    def tree(s):
        if s.op == "leaf": return ["leaf", s.args[0]]
        return [s.op] + [a.tree() for a in s.args]

    def ev(s, g, leaves):
        if s.op == "leaf": return leaves[s.args[0]]
        if s.op in UN: return UN[s.op](g, s.args[0].ev(g, leaves))
        return BIN[s.op](g, s.args[0].ev(g, leaves), s.args[1].ev(g, leaves))


def leaf_values(g, colors):
    d = {"ALL": g.all, "edge": edge(g)}
    for k in colors: d[f"color({k})"] = g.color[k]
    for dd, mm in g.has.items(): d[f"has({dd})"] = mm
    for n in LIB_LEAVES: d[n] = leaf_of(g, n)
    return d


LEAF_COST = {"edge": 1}
LIB_LEAVES = {}


def leaf_of(g, name):
    if name == "ALL": return g.all
    if name == "edge": return edge(g)
    if name.startswith("color("): return g.color[int(name[6:-1])]
    if name.startswith("has("): return g.has[name[4:-1]]
    return ev_tree(LIB_LEAVES[name], g, {})


def ev_tree(t, g, env):
    if t[0] == "var": return env[t[1]]
    if t[0] == "leaf": return leaf_of(g, t[1])
    if t[0] in UN: return UN[t[0]](g, ev_tree(t[1], g, env))
    return BIN[t[0]](g, ev_tree(t[1], g, env), ev_tree(t[2], g, env))


def load_library(path):
    for a in json.load(open(path)):
        if not a["params"]:
            LIB_LEAVES[a["name"]] = a["body"]
            LEAF_COST[a["name"]] = 1
        else:
            UN[a["name"]] = (lambda b: lambda g, s: ev_tree(b, g, {"X": s}))(a["body"])
            add_grows([a["name"]])
            PIECE_NB.append(a["name"])

# ---------------------------------------------------------------------------
# KEY: numbers measured on a piece

MEASURES = {"|P|": lambda g, p: p.bit_count(), "|I(P)|": lambda g, p: lib_I(g, p).bit_count(), "|V(P)|": lambda g, p: lib_V(g, p).bit_count(),
            "|P & H(P)|": lambda g, p: (p & lib_H(g, p)).bit_count(), "|P & C(P)|": lambda g, p: (p & lib_C(g, p)).bit_count(), "1": lambda g, p: 1}


def key_exprs():
    base = [(n, 1 if n == "1" else 2, f) for n, f in MEASURES.items()]
    out = list(base)
    for k in (2, 3):
        for n, c, f in base:
            if n == "1": continue
            out.append((f"{n} mod {k}", c + 2, (lambda f, k: lambda g, p: f(g, p) % k)(f, k)))
            out.append((f"{n} div {k}", c + 2, (lambda f, k: lambda g, p: f(g, p) // k)(f, k)))
    for i, (n1, c1, f1) in enumerate(base):
        for n2, c2, f2 in base[i + 1:]:
            if "1" in (n1, n2): continue
            out.append((f"{n1} - {n2}", c1 + c2 + 1, (lambda a, b: lambda g, p: a(g, p) - b(g, p))(f1, f2)))
            out.append((f"{n1} * {n2}", c1 + c2 + 1, (lambda a, b: lambda g, p: a(g, p) * b(g, p))(f1, f2)))
    return sorted(out, key=lambda e: e[1])


KEYS = key_exprs()


def piece_outcomes(grids, outs, wheres, nb):
    """For every training piece: the color it becomes, or 'keep'. None if a piece is not uniform."""
    res = []
    for j, (g, o, w) in enumerate(zip(grids, outs, wheres)):
        for p in pieces(g, w, nb):
            idx = [i for i in range(g.n) if p >> i & 1]
            if all(o[i] == g.c[i] for i in idx):
                res.append((g, p, "keep", j))
                continue
            cols = {o[i] for i in idx}
            if len(cols) != 1: return None
            res.append((g, p, cols.pop(), j))
    return res


def best_table(outcomes):
    best = None
    for name, cost, f in KEYS:
        table, keep, pairs, ok = {}, set(), {}, True
        for g, p, v, j in outcomes:
            k = f(g, p)
            if v == "keep":
                keep.add(k)
                continue
            if table.setdefault(k, v) != v:
                ok = False
                break
            pairs.setdefault(k, set()).add(j)
        if not ok or not table or keep & table.keys(): continue
        if any(len(js) < 2 for js in pairs.values()): continue
        score = cost + 2 * len(table)
        if best is None or score < best[0]:
            best = (score, name, f, table)
    return best


def solve(task, budget, max_size):
    train = task["train"]
    if any(len(p["input"]) != len(p["output"]) or len(p["input"][0]) != len(p["output"][0]) for p in train): return None
    grids = [m.Grid(p["input"]) for p in train]
    outs = [flat(p["output"]) for p in train]
    changed = tuple(sum(1 << i for i in range(g.n) if o[i] != g.c[i]) for g, o in zip(grids, outs))
    if not any(changed): return None
    colors = sorted({v for g in grids for v in g.c})
    lv = [leaf_values(g, colors) for g in grids]
    names = list(lv[0])
    deadline = time.time() + budget
    seen, by_size, best = set(), {}, [None]

    def consider(e):
        if any(c & ~v for c, v in zip(changed, e.vals)): return
        for nb in PIECE_NB:
            oc = piece_outcomes(grids, outs, e.vals, nb)
            if oc is None: continue
            t = best_table(oc)
            if t is None: continue
            score = e.size + t[0] + (nb != "N")
            if best[0] is None or score < best[0][0]:
                best[0] = (score, e, t, nb)

    def add(e):
        if e.vals in seen: return
        seen.add(e.vals)
        by_size.setdefault(e.size, []).append(e)
        consider(e)

    for n in names:
        add(X("leaf", (n,), LEAF_COST.get(n, 2), tuple(d[n] for d in lv)))
    for size in range(2, max_size + 1):
        if time.time() > deadline: break
        if best[0] and best[0][0] <= size: break
        for op, f in UN.items():
            for a in list(by_size.get(size - 1, [])):
                add(X(op, (a,), size, tuple(f(g, v) for g, v in zip(grids, a.vals))))
        for i in range(1, size - 1):
            j = size - 1 - i
            for a in by_size.get(i, [])[:600]:
                for b in by_size.get(j, [])[:600]:
                    if time.time() > deadline: break
                    for op, f in BIN.items():
                        if op in ("|", "&") and i > j: continue
                        add(X(op, (a, b), size, tuple(f(g, x, y) for g, x, y in zip(grids, a.vals, b.vals))))

        def rank(e):
            return -sum(max(m.jaccard(v, c), m.jaccard(v, g.all & ~c)) for v, c, g in zip(e.vals, changed, grids))
        by_size.setdefault(size, []).sort(key=rank)
        by_size[size] = by_size[size][:4000]
    if not best[0]: return None
    score, e, (tscore, kname, kf, table), nb = best[0]
    return {"where": e.text(), "tree": e.tree(), "pieces": nb, "key": kname, "table": {str(k): v for k, v in table.items()}, "length": score, "expr": e, "keyf": kf, "tablem": table, "colors": colors}


def predict(sol, grid):
    g = m.Grid(grid)
    lv = leaf_values(g, sol["colors"])
    w = sol["expr"].ev(g, lv)
    out = list(g.c)
    for p in pieces(g, w, sol["pieces"]):
        v = sol["tablem"].get(sol["keyf"](g, p))
        if v is not None:
            for i in range(g.n):
                if p >> i & 1: out[i] = v
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ids", nargs="*")
    ap.add_argument("--budget", type=float, default=90)
    ap.add_argument("--size", type=int, default=12)
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--jobs", type=int, default=1)
    ap.add_argument("--lib")
    args = ap.parse_args()
    ids = sorted(f[:-5] for f in os.listdir(m.DATA)) if args.all else args.ids
    if args.lib: load_library(args.lib)
    jobs = [(tid, args.budget, args.size, args.lib) for tid in ids]
    solved, found = [], []
    if args.jobs > 1:
        import multiprocessing as mp
        with mp.Pool(args.jobs) as pool:
            recs = pool.imap_unordered(run_one, jobs)
            for rec in recs:
                print(json.dumps(rec), flush=True)
                if "test" in rec: found.append(rec["task"])
                if rec.get("test") == "correct": solved.append(rec["task"])
    else:
        for j in jobs:
            rec = run_one(j)
            print(json.dumps(rec), flush=True)
            if "test" in rec: found.append(rec["task"])
            if rec.get("test") == "correct": solved.append(rec["task"])
    print(json.dumps({"solved": len(solved), "programs_found": len(found), "of": len(ids), "tasks": sorted(solved)}))


def run_one(job):
    tid, budget, size, lib = job
    if lib and not LIB_LEAVES and not any(k not in BASE_UN for k in UN): load_library(lib)
    t = json.load(open(os.path.join(m.DATA, tid + ".json")))
    t0 = time.time()
    try:
        sol = solve(t, budget, size)
    except Exception as e:
        return {"task": tid, "error": str(e)}
    rec = {"task": tid, "s": round(time.time() - t0, 1)}
    if sol:
        try:
            preds = [predict(sol, p["input"]) for p in t["test"]]
            ok = all(pr == flat(p["output"]) for pr, p in zip(preds, t["test"]))
        except Exception:
            ok = False
        rec.update({k: sol[k] for k in ("where", "tree", "pieces", "key", "table", "length")}, test="correct" if ok else "wrong")
    else:
        rec["result"] = "no program"
    return rec


if __name__ == "__main__":
    main()
