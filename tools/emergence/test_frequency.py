import json
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path


def vote(rows, divider=5):
    n = len(rows)
    width = 2 * n + 1
    counts = Counter(c for row in rows for c in row)
    (winner, first), (_, second) = counts.most_common(2)
    assert width > first > second and not {divider, 0}.intersection(counts)
    grid = rows + [[divider] * width] + [[0] * width for _ in rows]
    target = [row.copy() for row in grid]
    target[-1][n] = winner
    return {"input": grid, "output": target}


def main(cli):
    train = [
        vote([[2, 3, 3, 1, 1], [9, 9, 3, 8, 3]]),
        vote([[6, 7, 6]]),
        vote([[2, 4, 4, 2, 9, 9, 2], [8, 7, 3, 6, 8, 3, 1], [2, 4, 3, 2, 1, 6, 7]]),
    ]
    tests = [vote([[8, 9, 2, 8, 3], [8, 6, 6, 8, 9]], 4), vote([[2, 1, 2]], 9)]
    with tempfile.TemporaryDirectory() as folder:
        for name, examples in [("forward", train), ("reverse", train[::-1])]:
            (Path(folder) / (name + ".json")).write_text(json.dumps({"train": examples, "test": tests}))
        lines = subprocess.check_output([cli, "loop", "-d", folder, "--dump-pool-hit"], text=True).splitlines()
    rows = [json.loads(line) for line in lines if line.startswith("{")]
    assert rows[-1]["tasks"] == 2
    for row in rows[:-1]:
        assert row["correct_rank"] == 1 and row["top1"] == "correct", row
        assert row["program"].startswith("by frequency"), row
    assert rows[0]["program"] == rows[1]["program"]


if __name__ == "__main__":
    main(sys.argv[1])
