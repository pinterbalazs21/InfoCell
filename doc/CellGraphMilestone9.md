# CellGraph Milestone 9: cover and order

Date: 2026-12-20. Branch `cellgraph`. Third step of [the plan](CellGraphNextPlan.md).

## What changed

**Ordered cover.** A rule used to be rejected if it was wrong on any cell it touched, even when a later rule repaints that cell. Now the last-acting rule is found first. The cells it settles are then ignored while the earlier rules are found. The result is one step:

`FOR(x in Pixel) { IF(HAS(x, columnBridge)) THEN SET color = 3 ELSE IF(HAS(x, rowBridge)) THEN SET color = 3 }`

- It uses the kernel's own `IF`. No new operation was added.
- All conditions read the same scene, so the order is explicit and is not searched.
- It replaces Milestone 8's way of combining rules.
- Every pixel branch must beat chance.

**Black as second background.** The background is the most common colour. If that gives no accepted program and black appears in every input, the task is tried again with black, including all folds.

**Benchmark output.** Generated tasks now also report the best partial program and the background used.

Not done from the plan: rules that read another rule's output are still found by search rounds, not by derived dependencies. Folds still search again instead of reusing masks.

## Results

Arm D. 48 tests pass.

| | Milestone 8 | Milestone 9 |
|---|---|---|
| ARC-1 training (400) | 91 | 100 |
| ARC-2 training (1000) | 137, 1 wrong | 152, 1 wrong |
| dev (275) | 19 | 20 |
| sealed (200) | 17, 1 wrong | 20, 1 wrong |
| holdout (134) | 12 | 14 |
| ARC-2 evaluation (119) | 0 | 0 |
| Loop ∪ arena, dev | 116 | 116 |
| Recovery, 4 runs (440) | 296, 9 wrong | 306, 7 wrong |
| 60 dev tasks, one process | 23.9 s | 27.5 s |

No ARC-1 solve was lost. The wrong answer in ARC-2 training is the sealed one; sealed is part of that set.

| Combined rules (of 140) | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Milestone 8, recovered / wrong | 118 / 2 | 83 / 6 | 31 / 5 | 13 / 6 |
| Milestone 9, recovered / wrong | 121 / 2 | 92 / 6 | 39 / 7 | 14 / 5 |

| Targets | Result |
|---|---|
| Depth 2 at 60% | Met: 66% |
| Depth 3 at 40% | Missed: 28% |
| sealed +5 | Missed: +3 |
| Kill line: depth 2 below 40% | Not reached |

**Best two.** The two cheapest different answers without the gate, as the plan asks:

| | Gated | Best two |
|---|---|---|
| dev | 20 | 25, 15 wrong |
| ARC-1 training | 100 | 129, 22 wrong |
| sealed | 20, 1 wrong | 26, 18 wrong |
| holdout | 14 | 16, 6 wrong |
| ARC-2 evaluation | 0 | 0, 5 wrong |

## Findings

1. **Evaluation is not a gate problem.** Only 5 of 119 tasks have any program that fits their demos, and all 5 answers are wrong. The median error explained is 29%, against 42% on dev. The concepts are missing, which is Milestone 10.
2. **The depth benchmark has a flaw.** Its programs assume background 0, but in 115 of 560 tasks the solver picks another colour and sees different objects. Before the second background was added, depth 2 was 70% where the two agreed and 12% where they did not. The benchmark is unchanged, so its numbers stay comparable.
3. **Three rules are not limited by search length or rule choice.** Four or five rounds, and four ways of weighing evidence against cost, changed depth 3 by at most 2 of 140. All were dropped.
4. **The gate costs most at depth 2 and 3.** With three demos a fold has two, and "colour 2" and "smallest" often fit equally well. That is real ambiguity.
5. **The new dev solve is one Loop already has,** so the union is still 116.

Dev, ARC-1, recovery and depth were used to choose between variants. Sealed, holdout and evaluation were read once gated and once as *best two*, totals only.
