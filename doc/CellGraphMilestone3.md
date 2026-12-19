# CellGraph Milestone 3

The Release build passed 26 CellArena tests and 10 selected native cell tests.
With a 64-state budget, every correct prediction ranked first. All four arms
reported zero wrong predictions and zero execution errors on both splits.

| Arm | Dev / 275 | Sealed / 200 | Dev states | Sealed states |
|---|---:|---:|---:|---:|
| A grid | 9 | 5 | 3028 | 2312 |
| B input | 9 | 5 | 3028 | 2312 |
| C forward | 9 | 6 | 3162 | 2387 |
| D demand | 10 | 6 | 3028 | 2314 |

The three-round beam keeps joint scene and binding states, checks hash
collisions structurally, and retains per-demo and memory alternatives.
Frames must already reach the target dimensions. Later edits must reduce
total normalized error. A demanded binding can be inserted before the frame.
Finalists replay through JSON and program cells. Each fold must hit within
two distinct predictions, and each retained program must recur in a successful
fold. Removing the binding prefix must break at least one demo for a binding
to count.

Arm D solved one of the 44 dimension-changing misses from the cached
ci_wave3 dev run. It used a bound object set, a crop and descending-area
template stamps. Three of its ten solutions used SEQ. The matched-map
control yielded B/C/D scores of 9/9/10. The extra template capability is
specific to D, so the scores cannot isolate the effect of search direction.

The 15–25 dev and 10 sealed targets remain open. D expanded at most 26
states per dev task. Prioritize intermediate frames, translation before panel
reduction and evidence for partial edits. Keep LoopCompose until a paired
integration run verifies replacement coverage. No official scoring was run.

```text
python tools/explain/bench_cellgraph.py dev --budget 64
python tools/explain/bench_cellgraph.py dev --budget 64 --matched-maps --arms B C D
python tools/explain/bench_cellgraph.py sealed --budget 64
```

## Milestone 3.1 Baseline

Stabilization, execution contract ([CellGraphExecutionContract.md](CellGraphExecutionContract.md)), lazy scene-versioned bridges, LOPO parse caching, and per-stage profiling. 31/31 `CellArenaTest` pass (26 existing + 5 new correctness/recovery tests).

| Arm | Dev / 275 | Wrong | Wall (s) | States | Page detaches | Parse (s) | Select (s) | Branch (s) | Hash (s) | Replay (s) | Loop∪CG |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| A grid | 9 | 0 | 7.36 | 3015 | 136,768 | 5.08 | 8.83 | 15.74 | 5.73 | 1.39 | 114 |
| B input | 9 | 0 | 7.49 | 3015 | 136,768 | 5.10 | 9.02 | 15.93 | 5.85 | 1.32 | 114 |
| C forward | 9 | 0 | 8.04 | 3149 | 148,786 | 5.24 | 9.72 | 20.06 | 6.50 | 2.85 | 114 |
| D demand | 10 | 0 | 6.45 | 3015 | 137,516 | 5.55 | 10.25 | 17.15 | 6.63 | 1.65 | 115 (+1) |

## Milestone 3.2 Baseline

Kernel (`SEQ`, `SET`, `ERASE`, `MAP_SET`, `IF`, `FOR`, `REPEAT`) separated from the 7-adapter registry (`domainAdapters`); centralized `SynthCapabilities` with zero `SynthArm` branches inside proposers; equalized C/D template bindings; hardcoded `hasLargerSameColor -> Overlay(Or)` and `isLargest == false && colors > 1` removed and replaced by Bongard-induced template selectors. 33/33 `CellArenaTest` pass.

| Arm | Dev / 275 | Wrong | Wall (s) | States | Producer attempts | Mean MDL | Page detaches | Loop∪CG |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| A grid | 9 | 0 | 7.96 | 3022 | 111 | 6.22 | 137,172 | 114 |
| B input | 9 | 0 | 6.82 | 3022 | 111 | 6.22 | 137,172 | 114 |
| C forward | 10 | 0 | 5.88 | 3161 | 3,273 | 7.02 | 150,071 | 115 (+1) |
| D demand | 10 | 0 | 5.47 | 3022 | 231 | 7.02 | 138,096 | 115 (+1) |
