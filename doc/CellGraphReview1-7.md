# CellGraph review: Milestones 1 to 7

Date: 2026-12-20. Scores are arm D.

## The path so far

| Milestone | Main step | dev (275) | sealed (200) | ARC-1 (400) | Evaluation (119) |
|---|---|---|---|---|---|
| 1 | Cell arena, programs as cells | – | – | – | – |
| 2 | Four arms, bindings on demand | 2 (1 wrong) | 2 | – | – |
| 3 | Beam search, fold gate, kernel and adapters | 10 | 6 | – | – |
| 4 | Learner reads the slot schema | 11 | 6 | 35 | – |
| 5 | Pixel relations | 15 | 10 | 62 | 0 |
| 6 | Growth to a fixpoint | 15 | 10 | 65 | 0 |
| 7 | Canvas with links to the source | 18 | 15 | 85 | 0 |

ARC sets have had 0 wrong answers since Milestone 3.

## What worked

1. **New relations, not new search.** Milestones 5 and 7 gave nearly all the gain since Milestone 4, both by adding slots the learner could already read. Wider beams, slack steps and a learned prior gave nothing.
2. **The fold gate.** It kept ARC answers clean while the number of tested hypotheses grew from a handful to hundreds.
3. **Learning from the finished output and checking from the input** (Milestone 6). This is still underused: only growth does it.
4. **Programs as data.** Every answer can be read, replayed and stored.

## What did not work

1. **The four arms.** They have never differed by more than one or two tasks on ARC. Bindings on demand, the original thesis, mostly became unnecessary once edits could happen before a crop.
2. **ToolFinder.** No visible solve beyond one doubtful fit.
3. **Loop families as adapters.** 0 correct, 1 wrong.
4. **Adding to Loop.** The arena adds 2 tasks on dev. It reaches what Loop reaches, with less code and no wrong answers, but little that is new.
5. **Evaluation.** 0 of 119 at three milestones in a row, without a single answer.

## Claims that had to be corrected

- Milestone 4 called two-demo folds the main bottleneck. On ARC they are not: most tasks have no fitting program at all.
- The plan after Milestone 6 expected coverage to matter more than combining rules. The depth benchmark shows both matter: recovery falls from 86% to 5% between 1 and 4 rules.

## Open problems, most important first

1. **Rules do not add up.** Each step must lower the total error, must be found on its own, and only 3 rounds are allowed. A rule whose effect is partly hidden by a later rule is never proposed.
2. **Six proposers ask one question.** Each has its own loops, limits and evidence rules. The chance test covers pixel selectors only.
3. **CPU goes to proposing.** About 80%, mostly on tasks that stay unsolved. A handful of tasks take up to 45 s each.
4. **Constants without a reason.** `10 * err`, 24 terms, 6 colors, 4 rules, 8 links. None is a description length.
5. **Thin evidence.** One confirming fold is enough if the others are silent. The generated benchmarks still show 1 to 5 wrong answers per run.
6. **Evaluation looks different from training.** Output sizes are predicted right on about 85% of training tasks with a size law, but on 45% in evaluation. Gains on training may not carry over.
7. **Sealed is worn out.** It has been read at every milestone. Trust the new holdout more.
8. **Linux is not tested** since Milestone 3.

## What this means for Milestone 8

Merge the proposers into one table of sources before adding more relations. Every relation added now has to be wired into several proposers, and rules can only be combined where they share a table.
