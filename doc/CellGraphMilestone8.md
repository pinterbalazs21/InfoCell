# CellGraph Milestone 8: one source table

Date: 2026-12-20. Branch `cellgraph`. Second step of [the plan](CellGraphNextPlan.md).

## What changed

**One question instead of three proposers.** Paint, pixels and bridges are now one function, `explainColors`. For each colour source (a literal, a slot, a linked cell, a scene value) it marks the cells the source gets right and wrong, then looks for a selector that separates them. It runs the same way on objects, holes and pixels.

**Shared tables.** Each state has one table per cell type. Colour rules and motion read the same tables. Growth, motion and stamps keep their own logic, in the same file, `CellGraphSources.cc`. The solver file keeps frames, search and the fold gate.

**Selectors are bit masks.** Each test on a cell is computed once per table. A selector query is then a few word operations.

**Rules found together apply together.** The scene used to be parsed again between combined rules, so the first rule's output disturbed the second.

**Partial sources must beat chance.** This already held for pixels. It now also holds for a non-literal source that explains only part of a change on objects or holes.

**Gate: a longer wrong program no longer counts against a task.** If a fold finds a wrong program that costs more than one already known to fit every demo, it is not that fold's shortest description, so it is ignored. At least one fold must still confirm. This was not in the plan.

**Faster interpreter.** Ranks and counts are computed once per rule instead of once per cell.

## Results

Arm D. 45 tests pass.

| | Milestone 7 | Milestone 8 |
|---|---|---|
| ARC-1 training (400) | 85 | 91 |
| ARC-2 training (1000) | 127 | 137, 1 wrong |
| dev (275) | 18 | 19 |
| sealed (200) | 15 | 17, 1 wrong |
| holdout (134) | 11 | 12 |
| ARC-2 evaluation (119) | 0 | 0 |
| Loop ∪ arena, dev | 116 | 116 |
| Recovery, 4 runs (440) | 272, 11 wrong | 296, 9 wrong |
| 60 dev tasks, one process | 35.3 s | 23.4 s |
| of which proposing | 25.9 s | 15.6 s |
| dev / ARC-1 / ARC-2 training, 14 workers | 36 / 80 / 130 s | 25 / 44 / 101 s |

The wrong answer in ARC-2 training is the sealed one; sealed is part of that set.

| Combined rules (of 140) | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Milestone 7, recovered / wrong | 120 / 2 | 72 / 5 | 28 / 3 | 7 / 4 |
| Milestone 8, recovered / wrong | 118 / 2 | 83 / 6 | 31 / 5 | 13 / 6 |

| Targets | Result |
|---|---|
| Same solves | Met, with one explained loss |
| 0 wrong | Missed: 1 on sealed |
| Proposing CPU halved | Missed: 40% less |
| Solver under 1,200 lines | Met: 964, from 1,822 |

Solver, sources and induction together are 3,006 lines, from 2,966. The code is better separated, not smaller.

## The gate change, measured alone

| | Without | With |
|---|---|---|
| dev | 18 | 19 |
| ARC-1 training | 88 | 91 |
| holdout | 10 | 12 |
| sealed | 17, 0 wrong | 17, 1 wrong |
| Recovery (440) | 277, 9 wrong | 296, 9 wrong |
| Depth, all four (560) | 227, 17 wrong | 245, 19 wrong |

It was chosen on dev, ARC-1, recovery and depth. The sealed error was found afterwards, so nothing was tuned on it. The change is one condition in `synthesizePrograms` and easy to undo.

## Findings

1. **Lost: `253bf280` (ARC-1).** Its old program contained the contrived test `rowBridge != 3`. With one demo removed, two shorter wrong rules now come before it.
2. **Folds rarely repeat work.** Sharing program runs between the full search and the folds hit only 15% of the time, cost up to 1.6 GB and was slower. Dropped.
3. **A test was too easy.** Every demo in the domino legend test had the same layout, so a positional shortcut solved it without the legend. One demo now has a different layout.
4. **Evaluation is still 0 of 119.** The output size is right on 14 of 31 tasks with a size law, as before.

Sealed and holdout were read twice, as totals: the final run, and the version without the gate change. Evaluation was run once.
