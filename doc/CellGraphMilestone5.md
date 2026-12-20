# CellGraph Milestone 5: pixel relations

Date: 2026-12-20. Branch `cellgraph`, uncommitted. No plan existed for this milestone, so it started from the three "Next" items of Milestone 4. Measurement ruled out two of them and redirected the work to coverage.

## What the measurements said first

| Question | Result | Decision |
|---|---|---|
| Does the fold gate cost dev solves? | It rejects 1 correct and 2 wrong programs. 261 of 275 tasks have no fitting program. | Work on coverage. |
| Can a prior learned across tasks rank folds better? | About 3,600 labelled fold programs (ARC-1 training and dev). In folds with both right and wrong programs, the current cost already ranks a right one first in 54 of 64. The other 10 come from 6 tasks. | Dropped. |
| Do Loop families help as adapters? | Composed in both directions on the 161 dev tasks Loop misses: 0 correct, 1 wrong past the gate. | Built, measured, removed. |
| What do the missed tasks need? | In 89 of 161 the main change is a shape that is not in the input. | Give pixels relations. |

## What changed

**Pixel relations.** `Pixel` has new lazy slots, declared in the schema:
- references: `seenLeft, seenRight, seenUp, seenDown` (first other object in that direction), `touching`, `boxOf` (smallest bounding box around it), `hole`;
- colors: `mirrorXColor, mirrorYColor, halfTurnColor, transposeColor`.

**Pixel rules.** One proposer, `proposePixels`, writes `FOR(x in Pixel where ...) SET color`. Pixels with equal slot values are merged into one class first.

**Inducer.**
- New atoms: an optional slot is present, and two references are the same cell.
- Every atom must mention the cell. Numbers of two different cells are compared only under the same slot name.
- `CellTable` is shared by all inducer calls on an island.

**Gate.** A fold where no program fits is *silent*, not a contradiction. A program now needs at least one confirming fold and no contradicting one.

**CLI.** `--ungated`, `--audit-folds`, `--beam`.

## Results

Arm D, 0 wrong on all three sets:

| | Milestone 4 | Milestone 5 | Loop | Loop ∪ arena |
|---|---|---|---|---|
| ARC-1 training (400) | 35 | 62 | – | – |
| dev (275) | 11 | 15 | 114 | 115 |
| sealed (200) | 6 | 10 | 68 | 69 |

- **ARC-2 evaluation, aggregate only: 0 of 119**, 0 wrong, no answer on all of them. The seen task `13e47133` is excluded. Loop's last recorded score there is 3 of 119.
- ARC-2 training, all 1000 tasks, aggregate only: 91, 0 wrong. This contains dev and sealed.
- Arms A/B/C/D: dev 14/14/15/15, sealed 9/10/10/10.
- The gate change alone gives +2 on ARC-1 training and nothing on dev or sealed. Pixel relations give the rest.
- 31 of the 62 ARC-1 programs use a pixel rule, for example `FOR(x in Pixel where x.seenRight == x.seenUp) SET(x, color, 2)`.
- Recovery: dev families 72/120 and 76/120, held-out 65/100 and 62/100 (seeds 7 and 11), 1 to 5 wrong per run. Almost unchanged from Milestone 4.
- Time: dev arm D takes 21 s, up from 12 s.

**How far to trust these.** ARC-1 training and dev were inspected while developing, so their gains are optimistic. The sealed aggregate was read four times, but no choice was based on it.

## Status against the Milestone 4 targets

| Target | Now |
|---|---|
| dev 20–30 | 15, not met |
| sealed 12–18 | 10, not met |
| ≥5 extra dev solves over Loop | 1, not met |
| ≥70% recovery | 60–65%, not met |
| 0 wrong | Met on ARC; not on the generated benchmark |

## Open points

1. **The arena still adds almost nothing to Loop:** one task on dev, one on sealed. It reaches similar tasks with much less code and no wrong answers, but it does not yet reach new ones.
2. **`54d9e175` was lost.** Pixel steps push its first step out of the beam. Beam 10 does not bring it back and gives +2 on ARC-1 and 0 on dev for 30% more time, so the default stays 6.
3. **The bridge proposer stays.** Removing it loses two solves.
4. **ToolFinder** still contributes no visible dev solve except `84f2aca1` (`area - 3`). Its `World` cost was not reduced.

## Next

- Relations between pixels and *pairs* of objects, and growth repeated until nothing changes. Single-step pixel rules cannot draw paths that turn or stop on contact.
- Choose the next relations from the tasks both engines miss, so new solves add to Loop.
