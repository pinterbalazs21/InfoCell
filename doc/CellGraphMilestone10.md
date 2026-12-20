# CellGraph Milestone 10: objects and panels

Date: 2026-12-20. Branch `cellgraph`. Fourth step of [the plan](CellGraphNextPlan.md).

## What changed

Four new relations. None needs a new operation; the existing value sources, selectors and ordered cover read them.

| Relation | Meaning | Example program |
|---|---|---|
| `Pixel.layer0..3` | On a canvas, the pixel at the same place in each of the 2 to 4 equal parts of the input, with or without a one-cell separator | `IF(x.layer1.color != x.color) THEN SET 5 ELSE IF(x.layer2.color != x.color) THEN SET 6 …` |
| `Pixel.periodColor` | The colour at the same phase of the smallest 2D period of the grid, ignoring one mask colour | `SET(x, color, x.periodColor)` |
| `Object.dockDx`, `dockDy` | How far the object slides along a row, column or diagonal before it touches another object | `STEP(x, x.dockDx, x.dockDy)` |
| Per-object displacement | A move vector solved from object terms instead of a literal | `STEP(x, x.width, 0)` |

- A canvas is now also proposed when a crop fits, but only if every input splits into equal layers of the output size.
- Docking is computed only for connected objects, not for the colour classes of the `ByColor` parse.
- The docking numbers are hidden from selectors. Only the motion source reads them.
- The period search first keeps the widths and heights for which every row and column is periodic. This made its cost negligible.
- Solve records now include the best partial program and the background.

Before building anything, a Python probe checked which relations could predict the test output of unsolved dev and ARC-1 tasks as a lookup table. Single-cell relations helped little: 5 of 181 same-size dev tasks with today's relations, 12 with every candidate family. Panel layers and periodic completion were the two families with clear support, and both were built.

## Results

Arm D. 52 tests pass.

| | Milestone 9 | Milestone 10 |
|---|---|---|
| ARC-1 training (400) | 100 | 115 |
| ARC-2 training (1000) | 152, 1 wrong | 175, 1 wrong |
| dev (275) | 20 | 27 |
| sealed (200) | 20, 1 wrong | 20, 1 wrong |
| holdout (134) | 14 | 18 |
| ARC-2 evaluation (119) | 0 | 0 |
| Loop ∪ arena, dev | 116 | 116 |
| Recovery, 4 runs (440) | 306, 7 wrong | 306, 7 wrong |
| Median explained, unsolved dev | 42% | 42% |
| Median explained, unsolved evaluation | 29% | 35% |
| 60 dev tasks, one process | 27.8 s | 29.6 s |

| Combined rules (of 140) | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Milestone 9, recovered / wrong | 121 / 2 | 92 / 6 | 39 / 7 | 14 / 5 |
| Milestone 10, recovered / wrong | 121 / 2 | 92 / 6 | 39 / 7 | 13 / 6 |

New solves on dev and ARC-1, by relation: layers 12, periodic completion 5, a canvas proposed beside a crop 2, a move by the object's own size 2, docking 1. No Milestone 9 solve was lost.

**Best two** (the two cheapest different answers without the gate):

| | Gated | Best two |
|---|---|---|
| dev | 27 | 32, 15 wrong |
| ARC-1 training | 115 | 144, 22 wrong |
| sealed | 20, 1 wrong | 28, 18 wrong |
| holdout | 18 | 21, 6 wrong |
| ARC-2 evaluation | 0 | 0, 4 wrong |

| Targets | Result |
|---|---|
| Median explained on same-size misses from 37% to 60% | Missed: 42% on dev |
| sealed +10 | Missed: +0 |
| Kill line: holdout gain below a third of the dev rate | Not reached: holdout +3.0%, dev +2.5% |
| Plan check: evaluation at 4 or more after Milestone 10 | Failed: 0 |

## Findings

1. **Every visible relation also adds chance fits.** With the docking numbers visible to selectors, folds with two demos found cheaper wrong programs. That cost 7 recovered programs and 2 ARC-1 tasks. Hiding them from selectors, so only motion reads them, restored all of it. A relation should enter only the sources that use it.
2. **The gate rejects real solves.** Six unsolved tasks (five in ARC-1, one in dev) have a program that gives the right test answer without the gate. In five of them a fold with one demo fewer prefers a cheaper wrong program; in the sixth no fold finds anything. That is real ambiguity in small data, not a bug.
3. **The unsolved tasks need many different concepts.** Among unsolved dev tasks, 67 change several things, 49 draw new pixels, 41 shrink without being a crop, 27 recolour part of an object and 16 move objects. A sample of each kind showed a different concept in almost every task.
4. **Evaluation stays at 0.** Four of 119 tasks have a fitting program, and all four are wrong. The median explained rose from 29% to 35%. By the plan's own rule, hand-declared relations plus composition are not enough. The next question is how to invent relations, not which to add.
5. **Sealed did not move**, while holdout gained 4. Sealed guided many earlier decisions, so its flat result is the more cautious reading.
6. **Values lack negation.** ARC-1 `5521c0d9` moves objects up by their height. The program found is `STEP(x, 0, x.holeCount - x.height)`, which works only because those objects have no holes. The answer is right, but the program is not the shortest true description.

Dev, ARC-1, recovery and depth were used to choose between variants. Sealed, holdout and evaluation were read once gated and once as *best two*, totals only.
