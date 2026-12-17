# InfoCell `loop` Solver Architecture

Purely symbolic, explainable ARC solver in `src/cli/Loop*.cc`. Learned tables and equations execute through InfoCell (`tableExec::Runner` `std::Map<Number, Number>` + `for` loop via `cellExec`, and `ToolFinder::compileSetLoop`).

## Modules

- **`LoopCommands.cc`** — Entry point (`infocell-cli loop`), InfoCell `Runner`, `ToolFinder` slot/geo/block equations, unified MDL + Bayesian pass@2 `AnswerGroup` ranking, LOPO abstention gate (`kDummyCost = 25.0`).
- **`LoopFeatures.cc`** — Per-pixel/frame tables (`same`, `scale`, `colorScale`, `fixed`, `cells`, `downscale`, `blocks`), wildcards, LOPO generalization penalty, crops (`solveCrops`), and `proposePartial` (1-/2-key pure-precision partial pixel edits with `kCopy` fallback).
- **`LoopObjects.cc`** — 6-parse scene graphs (`parts4`, `figs8`, `multi8`, `byColor`, `bgRegions`, `figGround`), 1-/2-slot Bongard separators with AlexNot naturalness priors (subitizing `0..4` free, `>=5` penalized; rotation-invariant properties preferred), collision z-order, bridges/transfers/patch-match/stamps/gravity, and `proposePartial` (single-action delete/recolor/move/addition with diff-inferred `(dx, dy)` shifts and silhouette-diff progress).
- **`LoopEmerge.cc`** — C++ port of `tools/emergence/emerge.py`: stack-allocated 900-bit (`30x30`) diff-guided bitmask algebra (`N4/N8/DIAG/BORDER/FLOOD_BG/FLOOD_HOLE/RAY/BETWEEN/BBOX` + `&/|/-` + `seedColor`/`nearestRay4` synthesis), emitting both exact (`solveAll`) and partial (`proposePartial`) rules.
- **`LoopCompose.cc`** — Multi-round residual island composition (`solveResidualComposition`): expands static `Step1Ops` (including object-crop ops) plus dynamic partial steps from `objects::proposePartial`, `emerge::proposePartial`, and `features::proposePartial`; finishes with `D8+color`, local pixel tables, scale/tile, `solveCrops`, `features::solve`, `objects::solveAll`, `emerge::solveAll`, `dims::solveAll`, and `relational::solveAll`. Also includes `solvePanelWise` (per-panel decomposition on separator grids + `OR/AND/XOR/MAJORITY` panel/tile reductions) and `WHILE` fixpoint local growth.
- **`LoopDimensions.cc`** — Symmetry/period restoration, projections, packing, overlays, period tiles.
- **`LoopRelational.cc`** — Key/canvas region splits and relational joins (color-pair, shape-to-color, minimap, template-by-color).

## Core Principles

The `loop` command also tries a reversible grid of color ranks in `LoopFeatures`. Each input supplies its own palette, shared with its paired output. `frequencyConsensus` in `LoopCommands` reuses the feature solver and InfoCell table runner. It requires agreement from at least two feature keys before adding a prediction. See the [experiment ledger](ExperimentLedger.md) for measured results.

1. **Two-part MDL + Bayesian pass@2**: Every program must achieve 0 training error; distinct test predictions are ranked by posterior mass `sum(2^-effCost)`.
2. **Partial-progress baton passing**: Solvers (`objects`, `features`, `emerge`) emit strict-error-reducing partial steps into `LoopCompose` so multi-step rules compose without hand-coding each combination.
3. **Transfer discipline**: Never inspect `evaluation/` or `ARC-2-holdout` task IDs. Keep changes only if they transfer to unseen holdout without increasing `wrong`; prune zero-gain monolithic solvers.

## Benchmark Ledger (2-attempt / top-1, black-box eval aggregate only)

| Iteration | Key Change | ARC-1 Train (400) | ARC-2 Dev (409) | ARC-2 Holdout (200) | ARC-2 Eval (120) |
|---|---|---:|---:|---:|---:|
| Baseline | Working tree before campaign | `228` (`222` top1, `4` wrong) | `88` (`83`, `20` wrong) | `48` (`47`, `10` wrong) | `1/120` (`3` wrong) |
| `lhf1` | Naturalness cost prior + sharper LOPO gate + `objects` finisher | `228` (`222`, `4` wrong) | `89` (`84`, `16` wrong) | `48` (`47`, `10` wrong) | `1/120` (`0` wrong) |
| `iterB` | Majority-aware `backgroundOf`, 30×30 limits, `objects` + `features` `proposePartial` | — | `96` (`92`, `19` wrong) | `52` (`49`, `11` wrong) | `1/120` (`1` wrong) |
| `iterC` | `LoopEmerge` bitmask algebra + 20× speedup + `!=` Bongard negation | — | `99` (`95`, `19` wrong) | `51` (`48`, `12` wrong) | — |
| `iterD` | Calibrated `LoopEmerge` cost + `solvePanelWise` + silhouette moves + crop-first | — | `99` (`94`, `18` wrong) | `52` (`49`, `11` wrong) | **`2/120` (`2` top1, `0` wrong)** |
| `iterE` *(pruned)* | 1-shot jigsaw/anchor-stamp + Voronoi/rings + multi-bg fate | — | `99` (`±0`, +25s) | `52` (`±0`) | `2/120` (`±0`) |
| `iterF` *(current)* | Pruned `iterE`; added `emerge`/`dims`/`relational` finishers + diff-inferred `(dx, dy)` partial moves | **`237` (`233` top1, `9` wrong)** | **`100` (`96` top1, `19` wrong)** | **`52` (`49` top1, `11` wrong)** | **`2/120` (`2` top1, `0` wrong)** |

## What Still Separates `2/120` from `10+/120` on ARC-2 Eval

- **True object-to-object diff matching (`in_objs <-> out_objs`)**: Match D8-transformed, copied, split, or merged objects directly from input/output scenes and synthesize action proposers (copy-to-marker, attract-to-dock, connect-aligned, fit-into-hole) as composable partial steps rather than 1-shot solvers.
- **Depth-3+ emergent bitmask & `ToolFinder` constant lifting**: Extend `LoopEmerge` with `fix(S0, B[X])` loop synthesis and pass a `liftConstant` callback from `LoopCommands.cc` (after fixing the 2 failing `ToolFinder` set tests) into `LoopObjects`/`LoopDimensions`.
- **Offline Stitch library learning + symbolic slipnet**: Mine recurring multi-step ASTs from solved training programs into named macro-ops (`--library` read-only at test time).
