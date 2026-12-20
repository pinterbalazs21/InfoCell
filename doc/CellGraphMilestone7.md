# CellGraph Milestone 7: canvas and depth

Date: 2026-12-20. Branch `cellgraph`. First step of [the plan](CellGraphNextPlan.md).

## What changed

**Canvas.** `CANVAS(width, height, fill)` makes a new grid of any size.
- Width and height are solved from the demos: a constant, the input size times, divided by, plus or minus a constant, a count, or an object's size.
- Every canvas pixel is linked to its source. The links are ordinary slots, so the learner needed no new rule kind:
  - `tile`: the input repeats (wrap);
  - `bounce`: the input repeats mirrored;
  - `inset`: the input sits in the middle;
  - `block`: the input is scaled up or down;
  - `turned`: rows and columns swapped;
  - `part`: the matching input panel;
  - `tileX, tileY`: which copy the pixel is in.
- `007bbfb7` is now `FOR(x in Pixel where x.block.color != x.color) SET color = x.tile.color`. This is the "cell with two parents" idea from notes.txt.

**Combined rules.** Pixel rules that are each right everywhere they fire are also tried together, up to 4 in one step.

**Measuring.**
- *Holdout:* 134 ARC-2 training tasks that are in neither dev nor sealed.
- *Depth benchmark:* 1 to 4 random rules combined on ARC-1 training inputs, 140 tasks per depth.
- Each run also reports the share of correct output sizes and the median error explained.

## Results

Arm D, 0 wrong on every ARC set. 45 tests pass.

| | Milestone 6 | Milestone 7 |
|---|---|---|
| ARC-1 training (400) | 65 | 85 |
| ARC-2 training (1000) | 95 | 127 |
| dev (275) | 15 | 18 |
| sealed (200) | 10 | 15 |
| holdout (134) | – | 11 |
| ARC-2 evaluation (119) | 0 | 0 |
| Loop ∪ arena, dev | 116 | 116 |
| dev time, 14 workers | 35 s | 36 s |

| Combined rules | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Recovered (of 140) | 120 (86%) | 72 (51%) | 28 (20%) | 7 (5%) |
| Wrong | 2 | 5 | 3 | 4 |

| Targets | Result |
|---|---|
| Correct test size on 30 of the 57 tasks with no frame | Met: 34 |
| dev +4 | Missed: +3 |

## Findings

1. **Combining rules is a bottleneck of its own.** If rules were found independently, 86% at depth 1 would give about 73%, 63% and 54%. The real numbers are 51%, 20% and 5%.
2. **Evaluation sizes follow other laws.** Of the tasks with a size law, the predicted size is right on 58 of 67 in dev, 34 of 40 in the holdout, but only 14 of 31 in evaluation.
3. **A canvas can imitate a crop.** A solid output is explained by any coincidental size. This cost 4 to 9 recovery tasks of 100–120 per run, so a canvas is now tried only when no crop fits. Recovery is back to 70 and 75 of 120 (72 and 76 before) and 65 and 62 of 100 (unchanged). The rule costs one dev task, `be03b35f`.
4. **The new dev solves are ones Loop already has,** so the union did not grow.
5. `a85d4709` (ARC-1) was lost. Its old program was a contrived fit with cost 30.

Dev, ARC-1 training and recovery were used to choose between variants. Sealed, holdout and evaluation were read only as totals, twice: before and after the fix in point 3.
