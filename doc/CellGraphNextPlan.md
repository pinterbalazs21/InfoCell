# CellGraph roadmap for ARC-AGI-2

Updated 2026-12-21 on `cellgraph`. Aim for exact solutions on every eligible task with symbolic, replayable programs. The next experiment tests whether the learner can reconstruct missing relations.

## What changed the priority

| Measure | Milestone 6 | Milestone 10 |
|---|---:|---:|
| CellGraph dev solves / 275 | 15 | 27 |
| Loop ∪ CellGraph dev solves | 116 | 116 |
| CellGraph official solves / 119, reported aggregate | 0 | 0 |

The working tree reproduced 27 dev solves at budget 64, with 26 first choices, 248 abstentions and zero wrong. Of those solves, 25 overlap the cached Loop baseline. The union is an upper bound until one selector actually chooses at most two answers per task. [Milestone 10](CellGraphMilestone10.md) also reports 121/140 recoveries for one rule and 13/140 for four. That gap deserves a separate experiment from relation invention.

## Next experiments in order

1. **R1 — Finish the runtime check.** Against `2142e14`, all 41 column hashes matched on 1,718 ARC-1 training inputs × four parse modes × original and 7×6 blank canvas (52,665,484 reads including missing values and reference IDs). The final paired probe took 6.95 vs 6.80 CPU seconds. Repeat with the full solver at budget 64 and compare individual dev predictions and median CPU across paired runs. Require no lost solves, no extra wrong answers and at most 10% more CPU. Both background attempts now count toward work.
2. **R2 — Recover hidden families.** Disable one family at a time in selectors, sources, caches and aliases. First reproduce the reported denominator of 92 dependent solves and count each task once in the overall rate. Rebuild terms inside each training fold. Charge for constants, directions, arity and search breadth. Serialize the actual term and replay it on new inputs. Keep distinct alternatives for indistinguishable training observations. Target at least 70% recovery and zero additional wrong answers. Below 40%, inspect the failures before expanding the grammar.
3. **Test composition separately.** Freeze new generated program structures and seeds. Compare three runs at equal cost with the same inputs. Supply the correct relations, then the correct intermediate scene, then neither. The improvement from each hint separates missing vocabulary from failed sequencing. First target 26/140 at depth four with at most six wrong, preserving depth-one recovery. Use the existing depth suite for regression only.
4. **R3 — Prune by evidence.** Remove a hand relation only after a paired run shows that its replacement preserves individual solves, precision and runtime. Keep specialized implementations as test references until parity holds. Retain Loop as a baseline. Measure a real combined top-two policy, including lost solves and extra wrong answers.
5. **R4–R5 — Reuse and transfer.** Promote a term only if it saves total description length on separate training tasks after charging its definition. Add a constructor only for a recurring class of unexplained cases. Freeze the library and selection policy before transfer checks. Treat previously consulted splits as validation. Reserve official aggregate scoring for milestones.

**Pause** new task-specific slots, larger beams, broad Loop retirement and library mining until the corresponding experiment justifies them. Track exact solves, wrong predictions, abstentions, runtime and added coverage separately. No extrapolation from training coverage establishes a path to 100%.

<details>
<summary>Historical review of Milestones 4–6 and the original plan through Milestone 10</summary>


Date: 2026-12-20. Reviewed commits: `d709cfe` (Milestone 4, 5) and `d56c8b9` (Milestone 6). Goal: 100% on the ARC-2 evaluation set at low CPU. Milestone 7 is done: see [its report](CellGraphMilestone7.md). Section 1 and 3 numbers are from before it.

## 1. Where we stand

| | Arena | Loop | AlexNot (symbolic, published) |
|---|---|---|---|
| ARC-2 evaluation | 0/119, no answer on any task | 3/119 | 13.3% |
| CPU per evaluation task | at most 3.6 s | not measured here | 30 s |

- No known symbolic method gets close to 100%. This plan is a way to find out whether composition works, not a forecast of 100%.
- AlexNot's authors had played the public evaluation tasks by hand, so its 13.3% may be flattering.
- Much higher scores are reported for large neural models, at dollars per task. They don't fit the symbolic and low-CPU rules.

## 2. Review of the two commits

**Good**
- The learner reads the slot schema. A new relation needs no new learner code: diagonal sight and neighbor colors became usable just by being declared.
- Growth needed no new op. Learning from the finished output and checking from the input is the best idea in these commits, and the plan builds on it.
- 0 wrong on every ARC set.

**Problems, most important first**
1. **Little transfer.** Milestone 6 gained 3 on ARC-1 training and 4 on ARC-2 training, but dev stayed at 15, sealed at 10 and evaluation at 0. The arena adds 2 dev tasks and 1 sealed task to what Loop solves.
2. **Six proposers, one job.** `proposePaint`, `Pixels`, `Growth`, `Motion`, `Stamp` and `Bridges` each ask "where does this output value come from, and for which cells?" with their own loops and limits. The solver is 1,730 lines.
3. **CPU goes to proposing (80%), mostly on tasks that end unsolved.** Dev time rose from 21 s to 35 s for no net dev gain.
4. **Thin evidence can pass.** The gate at [CellGraphSolver.cc:1716](../src/cells/CellGraphSolver.cc#L1716) accepts one confirming fold when the others are silent. The chance test covers pixel selectors only. Recovery runs still have 1 to 5 wrong answers.
5. **Hidden constants.** `10 * err` in the search score, limits of 24 terms, 12 clauses, 6 colors and 4 writes. None is a description length.
6. **Fixed before the commit:** `keepSlots` moved a vector onto itself, which can empty it on Linux. The fix has not been run on Linux.

## 3. What the evidence says

Dev, arm D, 260 unsolved tasks:

| Finding | Number | Meaning |
|---|---|---|
| States used per task | about 14 of 64 | Search runs out of ideas, not budget |
| Beam 10 and 16 | no dev gain | More CPU does not help |
| Output size differs and no frame fits | 57 | Nothing can be tried today |
| ...of these, a simple size law predicts the test size | 37 (24 unsolved by Loop too) | The canvas can be learned |
| Same size, median error explained | 37% of 182 tasks | Partial rules exist but do not add up |
| Same size, nothing explained | 47 | Relations are missing |
| Solved programs with one step | 12 of 15 | Composition is almost untested |

The size laws tried were a constant, `a * feature + b`, or two features combined with `+`, `-` or `*`. Five of the 57 fitted the demos but missed the test size.

Two results from other engines agree:
- The ledger says evaluation tasks combine several rules, while training tasks are mostly one rule. Our older script engine fitted 5 evaluation tasks and generalized on none.
- AlexNot kept about half its ARC-1 score with a single search round. Its authors conclude that the priors matter more than the search.

**Conclusion:** the next gain should come from explaining parts independently and combining them, with more relations underneath. A larger search will not provide it.

## 4. The architecture: explain, cover, order

One pipeline replaces the six proposers.

**1. Canvas.** Output width, height and origin are ordinary obligations, solved from the scene by the existing `solveSceneValues`. The canvas is a `NEW` cell, filled from blank, the input, a crop or a tiling.

**2. Source table.** Each output cell asks where its value could come from. The sources are:
- a constant, the cell itself, or a pixel relation;
- an object under a pose (move, rotate, mirror, scale);
- a cell in another panel, or a legend entry.

Each source is stored as two bit masks over all output cells of all demos: where it is *right* and where it is *wrong*. Motion, stamp, bridge, paint and copy become rows of one table.

**3. Cover.** A rule is `selector × source`. It is valid if the selector touches none of the source's wrong cells. Choose the cheapest set of rules that covers the output, with cost in bits. Independent rules are found separately, so three rules cost about 3 × b to find instead of b³. This is the main CPU argument.

**4. Order from dependencies.** A rule may read the finished output, as growth does now. If rule B reads cells that rule A writes, A comes first. A cycle becomes a `REPEAT` to a fixpoint. Every program is then run from the input, so reading the output can't leak into the answer. Order is derived instead of searched.

**5. Residual.** Uncovered cells are typed obligations. Only they start a second round, on a scene that contains the explained part.

**6. Folds as masks.** Leaving out a demo clears its bits, and the cover is solved again. Literals and selectors must be chosen again from the remaining demos, because reusing them is how the hybrid gate leaked.

**7. Library, last.** Skeletons that recur across solved tasks become named cells, kept only while they save bits.

Loop stays frozen as a scoreboard and a list of relations to port. Wrapping its families as adapters was tried: 0 correct, 1 wrong.

## 5. Keeping CPU low

- **Budget in counted work, not seconds,** so results are repeatable. Aim for a mean of 2 CPU-seconds per task and a cap of 10.
- **Cheap sources first.** Open an expensive tier only if the cover leaves a residual the tier could explain.
- **Cache by scene version.** Pixel relations don't depend on the parse mode, so four modes should share them.
- **Masks, not arena copies.** Run a program only after its cover is complete.
- **Stop hopeless tasks early.** The slowest 10% of dev tasks use 40% of the CPU. If a tier explains nothing new, stop.
- **Folds only for fitted programs,** as today.

## 6. Milestones

Targets are proposals. Each milestone stops if it misses its kill line.

| | Work | Target | Kill line |
|---|---|---|---|
| **7. Measure and canvas** | New holdout, depth benchmark, explained fraction in the bench output, canvas step | Correct test size on 30 of the 57 tasks; dev +4 | Fewer than 20 sizes |
| **8. One source table** | Replace the six proposers | Same solves, 0 wrong, proposing CPU halved, solver under 1,200 lines | Any lost solve that cannot be explained |
| **9. Cover and order** | Independent rules, derived order, fold masks | Depth 2 recovery 60%, depth 3 40%; sealed +5 | Depth 2 below 40% |
| **10. Objects and panels** | Poses, local axes, panels, legends, sorting, counting as sources | Median explained on same-size misses from 37% to 60%; sealed +10 | Holdout gain below a third of the dev gain rate |
| **11. Library** | Recurring skeletons as cells | Fewer bits and less CPU at equal score | No saving on held-out tasks |

**Depth benchmark.** Extend the recovery generator to combine 1, 2, 3 and 4 known rules on real training inputs, and report recovery by depth. It measures what evaluation tasks seem to need without looking at them.

**New holdout.** Sealed has guided many decisions, so it is now a validation set. 134 ARC-2 training tasks are in neither dev nor sealed. CellGraph has only seen them inside the 1000-task total. They are clean for the arena but not for Loop, whose older dev split included them.

**Evaluation set.** Run once per milestone and record the total only. Report two numbers:
- *strict*: gated answers, as today;
- *best two*: the two cheapest different answers, gated or not. ARC allows two attempts and does not punish a wrong one.

**Steps towards 100%:** first solve above 0, then above Loop's 3, then 16 (AlexNot's level). If Milestone 10 ends below 4, composition plus hand-declared relations is not enough. The next question is then how to invent relations, not how to add more.

## 7. Not doing

- Larger beams, more rounds, or a learned prior over fits: all measured, no gain.
- New proposers for single tasks.
- The A/B/C/D comparison on ARC. The arms differ by one task; compare them on the depth benchmark.

## 8. Main risks

1. **Too many explanations.** With many sources, some will fit by chance. The chance test must count every `selector × source` pair tried, for objects as well as pixels.
2. **The size laws are optimistic.** A correct size is not a correct answer.
3. **Rules that overlap.** Where two rules write the same cell, drawing order matters (notes.txt, idea 5). Learn it from collisions, and use the second attempt when there are none.
4. **"Evaluation tasks combine several rules" is a ledger judgement,** not something measured here. The depth benchmark depends on it.

## Start with

Milestone 7, in this order: holdout and depth benchmark, then the canvas. The first two show whether the rest of the plan is working.

## Sources

- AlexNot: `doc/AlexNot2026.pdf` (score, CPU cost, ablations).
- Neural scores: [ARC Prize 2025 report](https://arxiv.org/html/2601.10904), [2026 survey](https://arxiv.org/html/2603.13372), [leaderboard mirror](https://pydantic.dev/models/benchmarks/arc_agi_2/). Read as search summaries, not checked in detail.
- Arena numbers: [Milestone 4](CellGraphMilestone4.md), [5](CellGraphMilestone5.md), [6](CellGraphMilestone6.md), and a temporary probe on dev.

</details>
