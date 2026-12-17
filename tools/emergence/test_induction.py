import json
import subprocess
import sys
import tempfile
from pathlib import Path

CLI = sys.argv[1] if len(sys.argv) > 1 else r"build\Release\bin\infocell-cli.exe"


def run_task(task, extra=None):
    extra = extra or ["--induction-only"]
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "syn.json"
        p.write_text(json.dumps(task))
        proc = subprocess.run([CLI, "loop", "-d", d, "-i", "syn", *extra], capture_output=True, text=True)
        for line in proc.stdout.splitlines():
            if line.startswith("{"):
                obj = json.loads(line)
                if "task" in obj:
                    return obj
    raise RuntimeError(f"no result: {proc.stderr}")


def make_sep_grid(cells, sep=5, cell_sz=2):
    R, C = len(cells), len(cells[0])
    H, W = R * cell_sz + (R - 1), C * cell_sz + (C - 1)
    g = [[sep] * W for _ in range(H)]
    for r in range(R):
        for c in range(C):
            for dy in range(cell_sz):
                for dx in range(cell_sz):
                    g[r * (cell_sz + 1) + dy][c * (cell_sz + 1) + dx] = cells[r][c]
    return g


def test_sepcolor_with_empty_row():
    def pair(r_seed, c_seed, col):
        inp = [[0] * 3 for _ in range(3)]
        inp[r_seed][c_seed] = col
        out = [row[:] for row in inp]
        for c in range(3):
            out[r_seed][c] = col
        return {"input": make_sep_grid(inp, sep=5, cell_sz=2), "output": make_sep_grid(out, sep=5, cell_sz=2)}

    task = {"train": [pair(0, 0, 2), pair(2, 1, 2), pair(0, 2, 2)], "test": [pair(1, 0, 2)]}
    r = run_task(task)
    assert r["test"] == "correct", f"sepcolor failed: {r}"

    task_rev = {"train": list(reversed(task["train"])), "test": task["test"]}
    r2 = run_task(task_rev)
    assert r2["test"] == "correct", f"sepcolor reversed failed: {r2}"


def test_blocks_grow_reduced():
    def expand(g, k=2):
        return [[g[y // k][x // k] for x in range(len(g[0]) * k)] for y in range(len(g) * k)]

    def pair(seed_x, col):
        inp = [[0] * 4 for _ in range(4)]
        inp[0][seed_x] = col
        out = [row[:] for row in inp]
        for y in range(4):
            out[y][seed_x] = col
        return {"input": expand(inp, 2), "output": expand(out, 2)}

    task = {"train": [pair(0, 3), pair(2, 3), pair(3, 3)], "test": [pair(1, 3)]}
    r = run_task(task)
    assert r["test"] == "correct", f"blocks grow failed: {r}"


def test_color_permutation_invariance():
    def pair(col):
        inp = [[0, 0, 0, 0], [0, col, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0]]
        out = [[0, col, 0, 0], [col, col, col, 0], [0, col, 0, 0], [0, 0, 0, 0]]
        return {"input": inp, "output": out}

    task = {"train": [pair(1), pair(4), pair(7)], "test": [pair(8)]}
    r = run_task(task)
    assert r["test"] == "correct", f"color perm failed: {r}"


def test_conflicting_branches_abstain():
    p1 = {"input": [[0, 1, 0], [0, 0, 0], [0, 0, 0]], "output": [[0, 2, 0], [0, 0, 0], [0, 0, 0]]}
    p2 = {"input": [[0, 1, 0], [0, 0, 0], [0, 0, 0]], "output": [[0, 3, 0], [0, 0, 0], [0, 0, 0]]}
    task = {"train": [p1, p2], "test": [{"input": [[0, 1, 0], [0, 0, 0], [0, 0, 0]], "output": [[0, 2, 0], [0, 0, 0], [0, 0, 0]]}]}
    r = run_task(task)
    assert r["test"] in ("none", "abstain"), f"conflicting branch should abstain/none: {r}"


def test_orbit_extrapolation():
    def pair(dx, dy, col):
        inp = [[0] * 9 for _ in range(9)]
        out = [[0] * 9 for _ in range(9)]
        for k in range(2):
            inp[1 + k * dy][1 + k * dx] = col
        for k in range(10):
            x, y = 1 + k * dx, 1 + k * dy
            if x < 9 and y < 9:
                out[y][x] = col
        return {"input": inp, "output": out}

    task = {"train": [pair(2, 0, 4), pair(0, 2, 4), pair(2, 2, 4)], "test": [pair(3, 1, 4)]}
    r = run_task(task)
    assert r["test"] == "correct", f"orbit failed: {r}"


def test_shortest_path_maze():
    def pair(gap_col):
        inp = [[0] * 7 for _ in range(7)]
        for x in range(7):
            if x != gap_col:
                inp[3][x] = 5
        inp[2][0] = 2
        inp[4][6] = 2
        out = [row[:] for row in inp]
        for x in range(1, gap_col + 1):
            out[2][x] = 2
        out[3][gap_col] = 2
        for x in range(gap_col, 6):
            out[4][x] = 2
        return {"input": inp, "output": out}

    task = {"train": [pair(1), pair(3), pair(5)], "test": [pair(2)]}
    r = run_task(task)
    assert r["test"] == "correct", f"shortest path failed: {r}"


def test_pivot_symmetry():
    def pair(ax, col):
        inp = [[0] * 7 for _ in range(5)]
        for y in range(5):
            inp[y][ax] = 5
        inp[1][ax - 1] = col
        inp[2][ax - 2] = col
        out = [row[:] for row in inp]
        out[1][ax + 1] = col
        out[2][ax + 2] = col
        return {"input": inp, "output": out}

    task = {"train": [pair(3, 2), pair(2, 4), pair(4, 1)], "test": [pair(3, 7)]}
    r = run_task(task)
    assert r["test"] == "correct", f"pivot sym failed: {r}"


def test_border_gravity():
    def pair(pts_top, pts_bot):
        inp = [[0] * 6 for _ in range(6)]
        for x in range(6):
            inp[0][x] = 2
            inp[5][x] = 3
        for x, y in pts_top:
            inp[y][x] = 2
        for x, y in pts_bot:
            inp[y][x] = 3
        out = [[0] * 6 for _ in range(6)]
        for x in range(6):
            out[0][x] = 2
            out[5][x] = 3
            nt = sum(1 for px, _ in pts_top if px == x)
            nb = sum(1 for px, _ in pts_bot if px == x)
            for k in range(nt):
                out[1 + k][x] = 2
            for k in range(nb):
                out[4 - k][x] = 3
        return {"input": inp, "output": out}

    task = {
        "train": [
            pair([(1, 3), (1, 4), (4, 2)], [(1, 2), (3, 1)]),
            pair([(2, 4), (5, 3)], [(2, 1), (2, 2), (4, 1)]),
            pair([(0, 2), (3, 4)], [(0, 4), (5, 2)]),
        ],
        "test": [pair([(2, 3), (4, 4)], [(2, 1), (4, 2)])],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"border gravity failed: {r}"


def test_tile_pattern_map():
    pat_a = [[5, 5, 5], [0, 0, 0], [0, 0, 0]]
    pat_b = [[0, 0, 0], [0, 5, 0], [0, 0, 0]]
    pat_c = [[5, 0, 0], [0, 5, 0], [0, 0, 5]]

    def build(seq):
        inp = [[0] * (3 * len(seq)) for _ in range(3)]
        out = [[0] * (3 * len(seq)) for _ in range(3)]
        for i, (pat, col) in enumerate(seq):
            for y in range(3):
                for x in range(3):
                    inp[y][3 * i + x] = pat[y][x]
                    out[y][3 * i + x] = col
        return {"input": inp, "output": out}

    task = {
        "train": [
            build([(pat_a, 6), (pat_b, 4)]),
            build([(pat_b, 4), (pat_c, 9)]),
            build([(pat_c, 9), (pat_a, 6)]),
        ],
        "test": [build([(pat_a, 6), (pat_c, 9), (pat_b, 4)])],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"tile pattern map failed: {r}"


def test_tile_summary_dim_change():
    pat_a = [[5, 5], [0, 0]]
    pat_b = [[0, 5], [5, 0]]
    pat_c = [[5, 0], [5, 5]]

    def build(grid_pats):
        R, C = len(grid_pats), len(grid_pats[0])
        inp = [[0] * (2 * C) for _ in range(2 * R)]
        out = [[0] * C for _ in range(R)]
        for r in range(R):
            for c in range(C):
                pat, col = grid_pats[r][c]
                out[r][c] = col
                for dy in range(2):
                    for dx in range(2):
                        inp[2 * r + dy][2 * c + dx] = pat[dy][dx]
        return {"input": inp, "output": out}

    task = {
        "train": [
            build([[(pat_a, 1), (pat_b, 2)], [(pat_c, 3), (pat_a, 1)]]),
            build([[(pat_b, 2), (pat_c, 3)], [(pat_a, 1), (pat_b, 2)]]),
            build([[(pat_c, 3), (pat_a, 1)], [(pat_b, 2), (pat_c, 3)]]),
        ],
        "test": [build([[(pat_a, 1), (pat_c, 3)], [(pat_c, 3), (pat_b, 2)]])],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"tile summary failed: {r}"


def test_multi_pivot_orbit_clipping():
    def pair(px, py, tx, ty):
        inp = [[0] * 7 for _ in range(7)]
        inp[py][px] = 1
        inp[ty][tx] = 6
        out = [[0] * 7 for _ in range(7)]
        out[py][px] = 1
        nx = px - (ty - py)
        ny = py + (tx - px)
        if 0 <= nx < 7 and 0 <= ny < 7:
            out[ny][nx] = 7
        return {"input": inp, "output": out}

    task = {
        "train": [pair(3, 3, 5, 3), pair(2, 2, 2, 0), pair(1, 5, 3, 5)],
        "test": [pair(4, 2, 6, 2)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"multi-pivot orbit failed: {r}"


def test_anchor_template_two_step():
    def pair(mx, my, ux, uy):
        inp = [[0] * 7 for _ in range(7)]
        inp[0][0] = 2
        inp[0][1] = 3
        inp[my][mx] = 3
        inp[uy][ux] = 8
        out = [[0] * 7 for _ in range(7)]
        out[my][mx - 1] = 2
        out[my][mx] = 3
        out[uy][ux] = 4
        return {"input": inp, "output": out}

    task = {
        "train": [pair(4, 3, 6, 6), pair(3, 5, 1, 6), pair(5, 2, 0, 5)],
        "test": [pair(4, 4, 6, 1)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"anchor template 2-step failed: {r}"


def test_cavity_plug_selector():
    def pair(good_x, bad_x):
        inp = [[0] * 9 for _ in range(7)]
        for x in range(9):
            inp[0][x] = 1
        inp[1][0] = 1
        inp[1][3] = 1
        for x in range(4, 9):
            inp[1][x] = 1
        # Pocket is (1,1) and (1,2) of width 2!
        # Good grey shape (width 2 with extra overhang below):
        inp[4][good_x] = 5
        inp[4][good_x + 1] = 5
        inp[5][good_x] = 5
        # Bad grey shape (width 3, cannot fit width-2 pocket without colliding with 1):
        inp[4][bad_x] = 5
        inp[4][bad_x + 1] = 5
        inp[4][bad_x + 2] = 5
        out = [row[:] for row in inp]
        out[4][good_x] = 2
        out[4][good_x + 1] = 2
        out[5][good_x] = 2
        return {"input": inp, "output": out}

    task = {
        "train": [pair(1, 5), pair(5, 0), pair(0, 4)],
        "test": [pair(2, 5)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"cavity plug failed: {r}"


def test_incontext_domino_colormap():
    def pair(c1, d1, c2, d2):
        inp = [[0] * 8 for _ in range(8)]
        inp[0][0], inp[0][1] = c1, d1
        inp[0][4], inp[0][5] = c2, d2
        for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1)):
            inp[3 + dy][1 + dx] = c1
            inp[4 + dy][5 + dx] = c2
        out = [row[:] for row in inp]
        for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1)):
            out[3 + dy][1 + dx] = d1
            out[4 + dy][5 + dx] = d2
        return {"input": inp, "output": out}

    task = {
        "train": [pair(2, 1, 3, 4), pair(6, 7, 8, 9), pair(1, 3, 4, 2)],
        "test": [pair(5, 9, 2, 7)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"incontext domino colormap failed: {r}"


def test_incontext_domino_dir_slide():
    def pair(col, tip, dx, dy):
        inp = [[0] * 8 for _ in range(8)]
        inp[1][1] = col
        inp[1 + dy][1 + dx] = tip
        for ox, oy in ((3, 3), (4, 3), (3, 4)):
            inp[oy][ox] = col
        out = [[0] * 8 for _ in range(8)]
        out[1][1] = col
        out[1 + dy][1 + dx] = tip
        step = 0
        while all(0 <= ox + (step + 1) * dx < 8 and 0 <= oy + (step + 1) * dy < 8 for ox, oy in ((3, 3), (4, 3), (3, 4))):
            step += 1
        for ox, oy in ((3, 3), (4, 3), (3, 4)):
            out[oy + step * dy][ox + step * dx] = col
        return {"input": inp, "output": out}

    task = {
        "train": [pair(2, 4, 1, 0), pair(3, 8, 0, 1), pair(6, 9, -1, 0)],
        "test": [pair(7, 1, 0, -1)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"incontext domino dir slide failed: {r}"


def test_incontext_shape_twin_d8():
    def pair(u_col, c_l, c_bar):
        inp = [[0] * 10 for _ in range(9)]
        for x, y in ((1, 1), (1, 2), (2, 2)):
            inp[y][x] = c_l
        for x, y in ((5, 1), (6, 1), (7, 1)):
            inp[y][x] = c_bar
        for x, y in ((1, 5), (2, 5), (1, 6)):
            inp[y][x] = u_col
        for x, y in ((6, 4), (6, 5), (6, 6)):
            inp[y][x] = u_col
        out = [row[:] for row in inp]
        for x, y in ((1, 5), (2, 5), (1, 6)):
            out[y][x] = c_l
        for x, y in ((6, 4), (6, 5), (6, 6)):
            out[y][x] = c_bar
        return {"input": inp, "output": out}

    task = {
        "train": [pair(5, 2, 3), pair(8, 4, 6), pair(1, 7, 9)],
        "test": [pair(3, 8, 2)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"incontext shape twin d8 failed: {r}"


def test_incontext_legend_panel_crop():
    def pair(sep, a, b, c, d):
        inp = [[0] * 6 for _ in range(8)]
        inp[0][1], inp[0][2] = a, b
        inp[1][3], inp[1][4] = c, d
        for x in range(6):
            inp[2][x] = sep
        for dx, dy in ((0, 0), (1, 0), (0, 1)):
            inp[4 + dy][1 + dx] = a
            inp[5 + dy][3 + dx] = c
        out = [row[:] for row in inp[3:]]
        for dx, dy in ((0, 0), (1, 0), (0, 1)):
            out[1 + dy][1 + dx] = b
            out[2 + dy][3 + dx] = d
        return {"input": inp, "output": out}

    task = {
        "train": [pair(5, 2, 3, 4, 1), pair(8, 6, 9, 7, 2), pair(1, 3, 4, 8, 6)],
        "test": [pair(5, 9, 2, 1, 7)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"incontext legend panel crop failed: {r}"


def test_outer_decor_hollow_square():
    def pair(sx, sy, rx, ry):
        inp = [[0] * 10 for _ in range(10)]
        for dx in range(3):
            for dy in range(3):
                if dx in (0, 2) or dy in (0, 2):
                    inp[sy + dy][sx + dx] = 6
        for dx in range(4):
            inp[ry][rx + dx] = 6
            inp[ry + 1][rx + dx] = 6
        out = [row[:] for row in inp]
        for bx, by in ((sx, sy - 1), (sx + 2, sy - 1), (sx, sy + 3), (sx + 2, sy + 3), (sx - 1, sy), (sx - 1, sy + 2), (sx + 3, sy), (sx + 3, sy + 2)):
            out[by][bx] = 2
        return {"input": inp, "output": out}

    task = {
        "train": [pair(2, 2, 5, 6), pair(5, 2, 1, 7), pair(2, 5, 5, 1)],
        "test": [pair(3, 3, 2, 7)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"outer decor hollow square failed: {r}"


def test_region_seed_flood():
    def pair(wx, wy, c1, c2):
        inp = [[0] * 9 for _ in range(9)]
        for y in range(9):
            inp[y][wx] = 5
        for x in range(9):
            inp[wy][x] = 5
        inp[1][1] = c1
        inp[7][7] = c2
        out = [row[:] for row in inp]
        for y in range(wy):
            for x in range(wx):
                out[y][x] = c1
        for y in range(wy + 1, 9):
            for x in range(wx + 1, 9):
                out[y][x] = c2
        return {"input": inp, "output": out}

    task = {
        "train": [pair(4, 4, 2, 3), pair(5, 3, 8, 4), pair(3, 5, 6, 1)],
        "test": [pair(4, 5, 9, 7)],
    }
    r = run_task(task)
    assert r["test"] == "correct", f"region seed flood failed: {r}"


if __name__ == "__main__":
    test_sepcolor_with_empty_row()
    test_blocks_grow_reduced()
    test_color_permutation_invariance()
    test_conflicting_branches_abstain()
    test_orbit_extrapolation()
    test_shortest_path_maze()
    test_pivot_symmetry()
    test_border_gravity()
    test_tile_pattern_map()
    test_tile_summary_dim_change()
    test_multi_pivot_orbit_clipping()
    test_anchor_template_two_step()
    test_cavity_plug_selector()
    test_incontext_domino_colormap()
    test_incontext_domino_dir_slide()
    test_incontext_shape_twin_d8()
    test_incontext_legend_panel_crop()
    test_outer_decor_hollow_square()
    test_region_seed_flood()
    print("All synthetic induction regressions passed!")
