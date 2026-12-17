import json
import subprocess
import sys
import tempfile
from pathlib import Path


def regions(n, wall, left, right):
    source = [[0] * n + [wall] + [0] * n for _ in range(n)]
    target = [row.copy() for row in source]
    for offset, palette in [(0, left), (n + 1, right)]:
        for i, color in enumerate(palette):
            source[i][offset + i] = color
        for y in range(n):
            for x in range(n):
                depth = min(x, y, n - 1 - x, n - 1 - y)
                target[y][offset + x] = palette[depth % len(palette)]
    return {"input": source, "output": target}


def main(cli):
    train = [regions(7, 5, [3, 1], [4]), regions(9, 6, [2], [1, 0, 7])]
    test = regions(11, 8, [6, 2, 1], [7, 4])
    with tempfile.TemporaryDirectory() as folder:
        for name, examples in [("forward", train), ("reverse", train[::-1])]:
            (Path(folder) / (name + ".json")).write_text(json.dumps({"train": examples, "test": [test]}))
        lines = subprocess.check_output([cli, "loop", "-d", folder, "--dump-pool-hit"], text=True).splitlines()
    rows = [json.loads(line) for line in lines if line.startswith("{")]
    assert rows[-1]["tasks"] == 2
    for row in rows[:-1]:
        assert row["correct_rank"] == 1 and row["top1"] == "correct", row
        assert "layers of each region" in row["program"], row
    assert rows[0]["program"] == rows[1]["program"]


if __name__ == "__main__":
    main(sys.argv[1])
