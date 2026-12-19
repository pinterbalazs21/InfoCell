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
