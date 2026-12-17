"""Search for notions from the InfoCell primitives on ARC-1 training grids.

Senses: pixel color, the four pixel links (up/down/left/right, missing at the edge), the grid's pixel list.
Primitives, one to one with the cell operations:
  GET link        up(S) down(S) left(S) right(S)   {p.d | p in S, HAS(p, d)}
  GET all links   N(S)                              the union of the four
  SAME on color   same(seed) | color(k)             { p | SAME(p.color, seed.color) } | { p | SAME(p.color, k) }
  HAS link        has(d)                            { p | HAS(p, d) }
  Set             S | T, S & T, S - T, ~S           std::Set add / contains / remove
  WHILE           fix(S0, B[X])                     X := S0; while B(X) != X: X := B(X)
The definitions a notion is checked against are never offered to the search.
"""

import argparse
import json
import os
import random
import sys
import time

DATA = os.environ.get("ARC1_TRAINING", "C:/devel/ARC-AGI/data/training")


class Grid:
    def __init__(self, g):
        self.h, self.w = len(g), len(g[0])
        self.n = self.w * self.h
        self.c = [v for r in g for v in r]
        self.all = (1 << self.n) - 1
        col0 = sum(1 << (y * self.w) for y in range(self.h))
        self.notcol0 = self.all & ~col0
        self.notcolL = self.all & ~(col0 << (self.w - 1))
        self.color = [sum(1 << i for i in range(self.n) if self.c[i] == k) for k in range(10)]
        self.has = {
            "up": self.all & ~((1 << self.w) - 1),
            "down": (1 << (self.n - self.w)) - 1,
            "left": self.notcol0,
            "right": self.notcolL,
        }

    def up(self, s): return s >> self.w
    def down(self, s): return (s << self.w) & self.all
    def left(self, s): return (s & self.notcol0) >> 1
    def right(self, s): return (s & self.notcolL) << 1
    def N(self, s): return self.up(s) | self.down(s) | self.left(s) | self.right(s)


# ---------------------------------------------------------------------------
# Reference notions (the hand-written derivations): used only as the check.

def ref_closure(g, seed_mask, allowed, eight):
    s = seed_mask
    while True:
        grow = g.N(s)
        if eight:
            grow |= g.up(g.left(s)) | g.up(g.right(s)) | g.down(g.left(s)) | g.down(g.right(s))
        t = s | (grow & allowed)
        if t == s:
            return s
        s = t


def ref_region(g, p): return ref_closure(g, 1 << p, g.color[g.c[p]], False)
def ref_object(g, p): return ref_closure(g, 1 << p, g.color[g.c[p]], True)


def ref_border(g, s):
    interior = s & g.down(s) & g.up(s) & g.left(s) & g.right(s)
    return s & ~interior


def ref_holes(g, bg):
    figure = g.all & ~g.color[bg]
    edge = g.all & ~(g.has["up"] & g.has["down"] & g.has["left"] & g.has["right"])
    outside = ref_closure(g, edge & ~figure, g.all & ~figure, False)
    return g.all & ~figure & ~outside


# ---------------------------------------------------------------------------
# Expressions: a tree, plus its value on every probe (vectorised over examples).

class E:
    __slots__ = ("op", "args", "size", "vals")

    def __init__(self, op, args, size, vals):
        self.op, self.args, self.size, self.vals = op, args, size, vals

    def text(self):
        a = [x.text() if isinstance(x, E) else str(x) for x in self.args]
        if self.op in ("|", "&", "-"):
            return f"({a[0]} {self.op} {a[1]})"
        if self.op == "~":
            return f"~{a[0]}"
        if self.op == "fix":
            return f"fix({a[0]}, X -> {a[1]})"
        if self.op == "leaf":
            return a[0]
        if self.op == "let":
            return "Y"
        return f"{self.op}({', '.join(a)})"

    def ev(self, g, ctx, X):
        op = self.op
        if op == "leaf":
            return ctx[self.args[0]] if self.args[0] != "X" else X
        if op == "let":
            return self.args[0].ev(g, ctx, X)
        if op == "fix":
            s = self.args[0].ev(g, ctx, X)
            for _ in range(g.n + 1):
                t = self.args[1].ev(g, ctx, s)
                if t == s:
                    return s
                s = t
            return None
        a = self.args[0].ev(g, ctx, X)
        if a is None:
            return None
        if op == "~": return g.all & ~a
        if op in ("up", "down", "left", "right", "N"): return getattr(g, op)(a)
        if op in LIB: return lib_eval(op, g, a)
        b = self.args[1].ev(g, ctx, X)
        if b is None:
            return None
        if op == "|": return a | b
        if op == "&": return a & b
        if op == "-": return a & ~b
        raise ValueError(op)


UNARY = ["up", "down", "left", "right", "N", "~"]
LIB = {}


def lib_eval(name, g, a):
    ctx = {"ALL": g.all, "seed": a, "input": a}
    for d, m in g.has.items():
        ctx[f"has({d})"] = m
    return LIB[name].ev(g, ctx, None)


def learn(name, e):
    """An emerged program becomes an operator: its seed / input is abstracted into the argument."""
    LIB[name] = e
    if name not in UNARY:
        UNARY.append(name)
BINARY = ("|", "&", "-")


def apply(op, grids, va, vb=None):
    if op == "~": return tuple(g.all & ~a for g, a in zip(grids, va))
    if op in ("up", "down", "left", "right", "N"):
        f = op
        return tuple(getattr(g, f)(a) for g, a in zip(grids, va))
    if op in LIB: return tuple(lib_eval(op, g, a) for g, a in zip(grids, va))
    if op == "|": return tuple(a | b for a, b in zip(va, vb))
    if op == "&": return tuple(a & b for a, b in zip(va, vb))
    if op == "-": return tuple(a & ~b for a, b in zip(va, vb))


def leaves(ctxs, grids, names, cost):
    out = []
    for name in names:
        vals = tuple(ctx[name] for ctx in ctxs)
        out.append(E("leaf", (name,), cost.get(name, 1), vals))
    return out


def jaccard(a, b):
    u = (a | b).bit_count()
    return 1.0 if u == 0 else (a & b).bit_count() / u


class Bank:
    """Bottom-up enumeration with observational equivalence and a relevance beam."""

    def __init__(self, grids, base, score, beam, deadline, combos=700):
        self.grids, self.score, self.beam, self.deadline, self.combos = grids, score, beam, deadline, combos
        self.seen = {}
        self.by_size = {}
        self.tried = 0
        for e in base:
            self.add(e)

    def add(self, e):
        self.tried += 1
        if e.vals in self.seen:
            return None
        self.seen[e.vals] = e
        self.by_size.setdefault(e.size, []).append(e)
        return e

    def grow(self, size, on_new):
        new = []
        for op in UNARY:
            for a in self.by_size.get(size - 1, []):
                if time.time() > self.deadline: return new
                e = self.add(E(op, (a,), size, apply(op, self.grids, a.vals)))
                if e:
                    new.append(e)
                    if on_new(e): return new
        for i in range(1, size - 1):
            j = size - 1 - i
            if i > j: break
            for a in self.by_size.get(i, [])[: self.combos]:
                for b in self.by_size.get(j, [])[: self.combos]:
                    if time.time() > self.deadline: return new
                    for op in BINARY:
                        for x, y in ((a, b), (b, a)) if op == "-" else ((a, b),):
                            e = self.add(E(op, (x, y), size, apply(op, self.grids, x.vals, y.vals)))
                            if e:
                                new.append(e)
                                if on_new(e): return new
        self.by_size.setdefault(size, []).sort(key=self.score, reverse=True)
        self.by_size[size] = self.by_size[size][: self.beam]
        return new


# ---------------------------------------------------------------------------
# Examples

def load_tasks(max_cells):
    tasks = {}
    for f in sorted(os.listdir(DATA)):
        t = json.load(open(os.path.join(DATA, f)))
        grids = [p[k] for p in t["train"] for k in ("input", "output")]
        if max(len(g) * len(g[0]) for g in grids) <= max_cells:
            tasks[f[:-5]] = t
    return tasks


def task_background(t):
    n, order = {}, []
    for p in t["train"]:
        for k in ("input", "output"):
            for r in p[k]:
                for v in r:
                    if v not in n: order.append(v)
                    n[v] = n.get(v, 0) + 1
    return max(order, key=lambda v: (n[v], -order.index(v)))


def seed_examples(tasks, count, rng, want):
    out = []
    ids = list(tasks)
    while len(out) < count:
        t = tasks[rng.choice(ids)]
        bg = task_background(t)
        p = rng.choice(t["train"])
        g = Grid(p[rng.choice(("input", "output"))])
        cand = [i for i in range(g.n) if want(g, i, bg)]
        if not cand: continue
        seed = rng.choice(cand)
        out.append((g, seed, bg))
    return out


def context(g, seed, inp=None, X=None):
    ctx = {"ALL": g.all}
    for k in range(10):
        ctx[f"color({k})"] = g.color[k]
    for d, m in g.has.items():
        ctx[f"has({d})"] = m
    if seed is not None:
        ctx["seed"] = 1 << seed
        ctx["same(seed)"] = g.color[g.c[seed]]
    if inp is not None:
        ctx["input"] = inp
    if X is not None:
        ctx["X"] = X
    return ctx


# ---------------------------------------------------------------------------
# Searches

LOG = []


def log(**kw):
    kw["t"] = round(time.time() - T0, 1)
    LOG.append(kw)
    print(json.dumps(kw), flush=True)


def closed_search(name, train, valid, leaf_names, cost, max_size, budget, extra_leaves=()):
    """train/valid: list of (grid, ctx, target)."""
    deadline = time.time() + budget
    grids = [g for g, _, _ in train]
    targets = tuple(t for _, _, t in train)
    base = leaves([c for _, c, _ in train], grids, leaf_names, cost) + [e for e in extra_leaves]
    found = []

    def score(e): return sum(max(jaccard(v, t), jaccard(v, g.all & ~t)) for v, t, g in zip(e.vals, targets, grids))

    def check(e):
        if e.vals != targets: return False
        ok = all(e.ev(g, c, None) == t for g, c, t in valid)
        log(target=name, candidate=e.text(), size=e.size, train="all equal", valid="all equal" if ok else "fails")
        if ok: found.append(e)
        return ok

    bank = Bank(grids, base, score, beam=4000, deadline=deadline)
    for e in base:
        if check(e): return found[0], bank.tried
    for size in range(2, max_size + 1):
        bank.grow(size, check)
        if found or time.time() > deadline: break
    return (found[0] if found else None), bank.tried


def fix_search(name, train, valid, s0_names, leaf_names, cost, max_body, budget, helper=None):
    """Targets reachable as fix(S0, B[X]). Bodies must keep the target fixed and grow by at most one link step."""
    deadline = time.time() + budget
    probes, pg = [], []
    for g, ctx, t in train:
        s0 = ctx[s0_names[0]]
        for X in (s0, t, t | g.N(t)):
            probes.append(dict(ctx, X=X))
            pg.append(g)
    tvals = [t for _, _, t in train]
    base = leaves(probes, pg, ["X"] + leaf_names, cost)
    if helper is not None:
        base.append(E("let", (helper,), 1, tuple(helper.ev(g, c, c["X"]) for g, c in zip(pg, probes))))
    found, tested = [], [0]

    def necessary(e):
        v = e.vals
        for i, (g, ctx, t) in enumerate(train):
            s0v, tv, wide = v[3 * i], v[3 * i + 1], v[3 * i + 2]
            s0 = ctx[s0_names[0]]
            dil = s0 | g.N(s0) | g.N(g.N(s0))
            if tv != t: return False                        # the target is a fixed point
            if s0v & ~t or s0v & ~dil: return False         # local growth, inside the target
            if (s0v & ~s0) == 0 and s0 != t: return False   # it makes progress
            twide = t | g.N(t)
            if wide & ~(twide | g.N(twide)): return False    # local
        return True

    def on_new(e):
        if not necessary(e): return False
        for s0n in s0_names:
            tested[0] += 1
            fx = E("fix", (E("leaf", (s0n,), 1, None), e), e.size + 2, None)
            if all(fx.ev(g, c, None) == t for g, c, t in train):
                ok = all(fx.ev(g, c, None) == t for g, c, t in valid)
                log(target=name, candidate=fx.text(), helper=helper.text() if helper is not None else None, size=fx.size + (helper.size if helper is not None else 0), train="all equal", valid="all equal" if ok else "fails")
                if ok:
                    found.append(fx)
                    return True
        return False

    def score(e):
        return sum(jaccard(e.vals[3 * i + 1], t) for i, t in enumerate(tvals))

    bank = Bank(pg, base, score, beam=6000, deadline=deadline)
    for size in range(2, max_body + 1):
        bank.grow(size, on_new)
        if found or time.time() > deadline: break
    return (found[0] if found else None), bank.tried, tested[0]


# ---------------------------------------------------------------------------

def helpers_for(train, leaf_names, cost, max_size, budget, keep):
    """Growth steps Y(X) that a body may share: Y(X) contains X, stays within two link steps, adds more than N does somewhere."""
    deadline = time.time() + budget
    probes, pg = [], []
    for g, ctx, t in train:
        for X in (ctx["seed"], t):
            probes.append(dict(ctx, X=X))
            pg.append(g)
    base = leaves(probes, pg, ["X"] + leaf_names, cost)
    bank = Bank(pg, base, lambda e: -e.size, 10 ** 5, deadline, combos=400)
    for size in range(2, max_size + 1):
        bank.grow(size, lambda e: False)
    out = []
    for e in bank.seen.values():
        good, beyond = True, False
        for v, g, c in zip(e.vals, pg, probes):
            X = c["X"]
            if v & X != X or v & ~(X | g.N(X) | g.N(g.N(X))):
                good = False
                break
            if v & ~(X | g.N(X)):
                beyond = True
        if good and beyond:
            out.append(e)
    out.sort(key=lambda e: e.size)
    return out[:keep], bank.tried


def curriculum(minutes, out):
    """Checkpoints chosen by hand; every definition is found by search, and each found one becomes an operator."""
    global T0
    T0 = time.time()
    end = T0 + minutes * 60
    rng = random.Random(11)
    tasks = load_tasks(225)
    cost = {k: 2 for k in ["same(seed)", "ALL"] + [f"color({k})" for k in range(10)] + [f"has({d})" for d in ("up", "down", "left", "right")]}
    cost.update({"seed": 1, "X": 1, "input": 1})
    preds = ["same(seed)", "ALL"] + [f"has({d})" for d in ("up", "down", "left", "right")]
    setpreds = ["ALL"] + [f"has({d})" for d in ("up", "down", "left", "right")]
    results = {}

    def rows(want, ref, n_train, n_valid, inp=None):
        ex = seed_examples(tasks, n_train + n_valid, rng, want)
        r = []
        for g, seed, bg in ex:
            i = inp(g, seed) if inp else None
            r.append((g, context(g, seed, i), ref(g, seed, bg, i)))
        return r[:n_train], r[n_train:]

    def budget(share): return max(5.0, min(share, end - time.time()))

    def record(name, e, tried, op=None):
        results[name] = {"program": e.text() if e else None, "size": e.size if e else None, "expressions_tried": tried, "operator": op if e else None}
        log(target=name, result=results[name])
        if e and op:
            learn(op, e)

    anyp = lambda g, i, bg: True
    region_of = lambda g, s: ref_region(g, s)

    tr, va = rows(anyp, lambda g, s, bg, i: g.left(1 << s) | g.right(1 << s), 30, 300)
    e, n = closed_search("horizontal neighbours", tr, va, ["seed"] + preds, cost, 7, budget(60))
    record("horizontal neighbours", e, n, "H")

    tr, va = rows(anyp, lambda g, s, bg, i: g.up(g.left(1 << s)) | g.up(g.right(1 << s)) | g.down(g.left(1 << s)) | g.down(g.right(1 << s)), 30, 300)
    e, n = closed_search("corner neighbours", tr, va, ["seed"] + preds, cost, 8, budget(120))
    record("corner neighbours", e, n, "C")

    tr, va = rows(lambda g, i, bg: g.c[i] != bg, lambda g, s, bg, i: ref_object(g, s), 30, 300)
    e, n, f = fix_search("object", tr, va, ["seed"], ["seed"] + preds, cost, 10, budget(300))
    record("object", e, n)

    tr, va = rows(anyp, lambda g, s, bg, i: i & g.up(i) & g.down(i), 30, 300, inp=region_of)
    e, n = closed_search("vertical inside", tr, va, ["input"] + setpreds, cost, 8, budget(120))
    record("vertical inside", e, n, "V")

    interior = lambda g, i: i & g.up(i) & g.down(i) & g.left(i) & g.right(i)
    tr, va = rows(anyp, lambda g, s, bg, i: interior(g, i), 30, 300, inp=region_of)
    e, n = closed_search("interior", tr, va, ["input"] + setpreds, cost, 8, budget(180))
    record("interior", e, n, "I")

    tr, va = rows(anyp, lambda g, s, bg, i: ref_border(g, i), 30, 300, inp=region_of)
    e, n = closed_search("border", tr, va, ["input"] + setpreds, cost, 8, budget(180))
    record("border", e, n)

    tr, va = rows(anyp, lambda g, s, bg, i: g.all & ~interior(g, g.all), 30, 300)
    e, n = closed_search("grid edge", tr, va, ["ALL"] + setpreds[1:], cost, 8, budget(120))
    record("grid edge", e, n)
    edge_e = e

    t = json.load(open(os.path.join(DATA, "00d62c1b.json")))
    hr = []
    for p in t["train"] + t["test"]:
        g, o = Grid(p["input"]), Grid(p["output"])
        diff = sum(1 << i for i in range(g.n) if g.c[i] != o.c[i])
        ctx = context(g, None)
        if edge_e:
            ctx["edge"] = edge_e.ev(g, ctx, None)
        hr.append((g, ctx, diff))
    tr, va = hr[: len(t["train"])], hr[len(t["train"]):]
    names = ["ALL", "color(0)", "color(3)"] + (["edge"] if edge_e else [])
    deadline = time.time() + budget(end - time.time() - 3)
    small = Bank([g for g, _, _ in tr], leaves([c for _, c, _ in tr], [g for g, _, _ in tr], names, {**cost, "edge": 1}), lambda e: -e.size, 10 ** 6, deadline)
    for sz in range(2, 5): small.grow(sz, lambda e: False)
    s0s = sorted([e for e in small.seen.values() if all(v and not (v & ~(c["color(0)"] & ~t)) for v, (_, c, t) in zip(e.vals, tr))], key=lambda e: e.size)
    log(target="holes", note=f"{len(s0s)} start sets inside the unchanged background")
    found, n = None, 0
    for s0 in s0s:
        if time.time() > deadline: break
        trs = [(g, dict(c, S0=s0.ev(g, c, None)), c["color(0)"] & ~t) for g, c, t in tr]
        vas = [(g, dict(c, S0=s0.ev(g, c, None)), c["color(0)"] & ~t) for g, c, t in va]
        e, n2, _ = fix_search("holes: outside", trs, vas, ["S0"], ["S0", "color(0)", "color(3)"], {**cost, "S0": 1}, 7, min(60, deadline - time.time()))
        n += n2
        if e:
            prog = E("-", (E("leaf", ("color(0)",), 2, None), E("fix", (s0, e.args[1]), s0.size + e.args[1].size + 1, None)), 0, None)
            ok = all(prog.ev(g, c, None) == t for g, c, t in tr + va)
            log(target="holes", candidate=prog.text(), train_and_valid=ok)
            if ok:
                found = prog
                break
    record("holes (00d62c1b changed pixels)", found, n)
    json.dump({"results": results, "log": LOG}, open(out, "w"), indent=1)
    print("done", round(time.time() - T0, 1), "s")


def main():
    global T0
    ap = argparse.ArgumentParser()
    ap.add_argument("--minutes", type=float, default=30)
    ap.add_argument("--out", default="emergence.json")
    ap.add_argument("--curriculum", action="store_true")
    args = ap.parse_args()
    if args.curriculum:
        return curriculum(args.minutes, args.out)
    T0 = time.time()
    end = T0 + args.minutes * 60
    rng = random.Random(7)
    tasks = load_tasks(225)
    seedcost = {k: 2 for k in ["same(seed)", "ALL"] + [f"color({k})" for k in range(10)] + [f"has({d})" for d in ("up", "down", "left", "right")]}
    seedcost.update({"seed": 1, "X": 1, "input": 1})
    preds = ["same(seed)", "ALL"] + [f"has({d})" for d in ("up", "down", "left", "right")]
    results = {}

    def remaining(share): return max(5.0, min(share, end - time.time()))

    def examples(want, ref, n_train, n_valid, inp=None):
        ex = seed_examples(tasks, n_train + n_valid, rng, want)
        rows = []
        for g, seed, bg in ex:
            i = inp(g, seed) if inp else None
            rows.append((g, context(g, seed, i), ref(g, seed, bg)))
        return rows[:n_train], rows[n_train:]

    def record(name, e, tried, extra=None):
        results[name] = {"program": e.text() if e else None, "size": e.size if e else None, "expressions_tried": tried, **(extra or {})}
        log(target=name, result=results[name])

    # 1. color class
    tr, va = examples(lambda g, i, bg: True, lambda g, s, bg: g.color[g.c[s]], 30, 300)
    e, tried = closed_search("color class", tr, va, ["seed"] + preds, seedcost, 4, remaining(60))
    record("color class", e, tried)

    # 2. region: closure must come out of WHILE
    tr, va = examples(lambda g, i, bg: True, lambda g, s, bg: ref_region(g, s), 30, 300)
    e, tried = closed_search("region (no WHILE)", tr, va, ["seed"] + preds, seedcost, 8, remaining(120))
    record("region (no WHILE)", e, tried)
    e, tried, fixes = fix_search("region", tr, va, ["seed"], ["seed"] + preds, seedcost, 9, remaining(300))
    record("region", e, tried, {"fix_runs": fixes})
    region_e = e

    # 3. area = |region| comes for free once region exists (std::Set size)

    # 4. object: 8-connected, from non-background seeds
    tr, va = examples(lambda g, i, bg: g.c[i] != bg, lambda g, s, bg: ref_object(g, s), 30, 300)
    obj_deadline = time.time() + remaining(600)
    e, tried, fixes = fix_search("object", tr, va, ["seed"], ["seed"] + preds, seedcost, 10, remaining(120))
    if not e:
        hs, htried = helpers_for(tr, preds, seedcost, 6, remaining(90), 60)
        log(target="object", note=f"{len(hs)} shared growth steps Y(X) to try")
        tried += htried
        for h in hs:
            if time.time() > obj_deadline: break
            e, t2, f2 = fix_search("object", tr, va, ["seed"], ["seed"] + preds, seedcost, 8, max(3.0, min(25.0, obj_deadline - time.time())), helper=h)
            tried += t2
            fixes += f2
            if e:
                e = E("fix", e.args, e.size + h.size, None)
                results["object helper Y"] = h.text()
                break
    record("object", e, tried, {"fix_runs": fixes})

    # 5. border of a region (region given as input, the shortcut)
    tr, va = examples(lambda g, i, bg: True, lambda g, s, bg: ref_border(g, ref_region(g, s)), 30, 300, inp=lambda g, s: ref_region(g, s))
    e, tried = closed_search("border", tr, va, ["input"] + preds, seedcost, 12, remaining(240))
    record("border", e, tried)

    # 6. holes, from the data of 00d62c1b only: the pixels the output changes
    t = tasks.get("00d62c1b") or json.load(open(os.path.join(DATA, "00d62c1b.json")))
    rows = []
    for p in t["train"] + t["test"]:
        g, o = Grid(p["input"]), Grid(p["output"])
        diff = sum(1 << i for i in range(g.n) if g.c[i] != o.c[i])
        rows.append((g, context(g, None), diff))
    tr, va = rows[: len(t["train"])], rows[len(t["train"]):]
    # the changed pixels as a closure from the grid edge: search for the outside first, governed by "disjoint from the target"
    edge_names = ["ALL", "color(0)", "color(3)"] + [f"has({d})" for d in ("up", "down", "left", "right")]
    budget = remaining(end - time.time() - 5)
    deadline = time.time() + budget
    small = Bank([g for g, _, _ in tr], leaves([c for _, c, _ in tr], [g for g, _, _ in tr], edge_names, seedcost), lambda e: 0, 10 ** 6, deadline)
    for s in range(2, 6): small.grow(s, lambda e: False)
    s0s = [e for e in small.seen.values() if all(v and not (v & ~(c["color(0)"] & ~t)) for v, (_, c, t) in zip(e.vals, tr))]
    log(target="holes", note=f"{len(s0s)} start sets disjoint from the changed pixels")
    found = None
    tried_total = 0
    for s0 in sorted(s0s, key=lambda e: e.size):
        if time.time() > deadline: break
        trs = [(g, dict(c, S0=s0.ev(g, c, None)), ref) for g, c, ref in tr]
        # the outside is unknown; ask the search for a closure from S0 that stays off the changed pixels and covers the rest of color(0)
        outs = [(g, c, c["color(0)"] & ~t) for g, c, t in trs]
        vas = [(g, dict(c, S0=s0.ev(g, c, None)), c["color(0)"] & ~t) for g, c, t in va]
        e, tried, fixes = fix_search("holes: outside", outs, vas, ["S0"], ["S0", "color(0)", "color(3)"] + [f"has({d})" for d in ("up", "down", "left", "right")], {**seedcost, "S0": 1}, 7, min(60, deadline - time.time()))
        tried_total += tried
        if e:
            outside = E("fix", (s0, e.args[1]), s0.size + e.args[1].size + 1, None)
            prog = E("-", (E("leaf", ("color(0)",), 2, None), outside), outside.size + 3, None)
            ok_tr = all(prog.ev(g, c, None) == t for g, c, t in tr)
            ok_va = all(prog.ev(g, c, None) == t for g, c, t in va)
            log(target="holes", candidate=prog.text(), train=ok_tr, valid=ok_va)
            if ok_tr and ok_va:
                found = prog
                break
    record("holes (00d62c1b changed pixels)", found, tried_total)

    json.dump({"results": results, "log": LOG}, open(args.out, "w"), indent=1)
    print("done", round(time.time() - T0, 1), "s")


if __name__ == "__main__":
    main()
