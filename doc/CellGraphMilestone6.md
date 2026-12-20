# CellGraph Milestone 6: growth

Date: 2026-12-20. Branch `cellgraph`. The starting point was the 160 dev tasks that neither Loop nor the arena solves.

## What changed

**More pixel relations.**
- Diagonal sight: `seenUpLeft, seenUpRight, seenDownLeft, seenDownRight`.
- The colors of the 8 neighbors: `leftColor`, `upLeftColor` and so on. They are empty outside the grid.

**Growth.** `REPEAT { FOR(x in Pixel where ...) SET color }` runs until nothing changes. No new op kind was needed.
- *Learning:* `proposeGrowth` reads neighbor colors from the finished output, where each drawn pixel's predecessor is already painted. It learns one clause per neighbor direction.
- *Checking:* the clauses are run from the input. Any clause that paints a wrong pixel is dropped, and the rest are added greedily, at most 4.

**Less chance.**
- A pixel selector is kept only if log2 C(n, positives) exceeds log2 of the number of atoms tried.
- Mirror and neighbor colors carry the same +0.5 cost as coordinates.

**Speed.** Pixel loops evaluate on one arena instead of copying it for every pixel. Values reached through a reference are computed once per target.

## Results

Arm D, 0 wrong on every ARC set:

| | Milestone 5 | Milestone 6 | Loop | Loop ∪ arena |
|---|---|---|---|---|
| ARC-1 training (400) | 62 | 65 | – | – |
| ARC-2 training (1000) | 91 | 95 | – | – |
| dev (275) | 15 | 15 | 114 | 116 |
| sealed (200) | 10 | 10 | 68 | 69 |
| ARC-2 evaluation (119), aggregate only | 0 | 0 | 3 (recorded earlier) | – |

- Arms A/B/C/D: dev 14/14/15/15, sealed 9/10/10/10.
- `712bf12e` is new and Loop does not solve it. `137f0df0` was lost; Loop solves it.
- Recovery is unchanged from Milestone 5: 72 and 76 of 120, held-out 65 and 62 of 100, 1 to 5 wrong per run.
- Time: dev 35 s, up from 21 s; the evaluation set takes 31 s on 14 workers.

ARC-1 training and dev were inspected while developing. Sealed and evaluation were read only as totals.
