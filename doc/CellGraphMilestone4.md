# CellGraph Milestone 4: generic induction

Date: 2026-12-19. Branch `cellgraph`, uncommitted.

## What changed

**Schema instead of percept lists.** Each slot is declared with a type: `Int, Coord, Bool, Color, Nominal, Ref, Set, Hidden` (`SymbolTable::declare`, `CellArena::materializeSchema`). The learner reads that schema, plus any undeclared slot it observes on cells. It no longer reads hand-written slot lists.

**Aggregates replace hand-written booleans.** New expressions are `RANK_DESC, RANK_ASC, COUNT_EQ, MAX, MIN, COUNT`:
- the population variable is `$`, and an optional `where` clause groups it;
- ranks count the population in the subject's own scene;
- ties are explicit.

These perception slots are removed: `isLargest, isSmallest, hasMostFg, hasLeastFg, hasUniqueFgCount, hasUniqueColorSet, hasLargerSameColor, isSquare, isRarestColor, isMostCommonColor, hasTwin`. `twinColor` became `twin` (a Ref). Division is exact-only.

**Induction core, `CellGraphInduction.{h,cc}`.** It is shared by every proposer and every arm:
- terms are enumerated from the schema: slots, one Ref hop, `.count`, and grouped or ungrouped ranks;
- evaluation is by value vectors (columns with slot ids resolved once, sorted rank tables);
- Bongard selectors include relational atoms (`x.width == x.height`, `x.color == Grid.mostFgColor`). Atoms are deduplicated by truth vector, keeping two explanations per vector;
- typed obligations: `solveCellValues`, `solveSceneValues` (up to two explanations), `functionalKeys`, `solveMapSources`, `literalTable`;
- ToolFinder is the numeric-relation oracle. It is memoized per `(x, y)` and gated by a cheap affine check;
- unresolved obligations are logged as residuals `Need<T.value>` and `Need<Map>`.

**Search.**
- *Edit→Frame.* A projected island defers a crop or `OVERLAY(Or)`. Its goal grid is pulled back into input coordinates, with −1 meaning don't care.
- *Correspondence.* Ambiguous object correspondences are resolved by a global vote instead of being dropped.
- *Slack.* `--slack` allows non-monotonic steps; the default is 0.
- *Frame gate.* Extremal crop frames pass a hypothesis-count gate: tested × chance < 1.

**Cost model.** Reading a `Coord` slot costs +0.5. The value comes from the schema, so the program ranking and the inducer share one prior.

**Generated benchmark.** `cellgraph --recovery N --seed S --split dev|validation`:
- dev families: recolor-largest, delete-color, move, color-map, crop-smallest, crop+recolor-by-marker;
- validation (held-out structures): recolor-square, recolor-by-area, hide-smaller-same-color, crop-unique-color, recolor-by-object-count.

**Fix.** `Compiler` cached two empty lists in function statics bound to the first `World`, so a second `World` in the same process crashed. They are now per-compiler members.

## Results

| | A | B | C | D | wrong | Loop ∪ CG |
|---|---|---|---|---|---|---|
| dev 275, M3.2 | 9 | 9 | 10 | 10 | 0 | 115 |
| dev 275, M4 | 10 | 10 | 11 | 11 | 0 | 115 |
| sealed 200, M3 | 5 | 5 | 6 | 6 | 0 | – |
| sealed 200, M4 | 5 | 6 | 6 | 6 | 0 | – |

Matched maps give the same dev scores: B10, C11, D11. Dev wall time for arm D is 11.6 s, up from 5.7 s. About 40% of the extra time is building one ToolFinder `World` per process.

Recovery, arm D, 20 tasks per family:

| split | seed 7 | seed 11 | wrong |
|---|---|---|---|
| dev (6 families) | 69/120 | 75/120 | 0 / 2 |
| validation (5 held-out) | 65/100 | 57/100 | 5 / 3 |

The four arms score the same on recovery: binding-dependent tasks are now solved by Edit→Crop, with no binding.

## Exit criteria

| criterion | status |
|---|---|
| New percept used with zero learner changes | Met. An undeclared slot is induced (`Milestone4_UndeclaredPerceptIsInducedWithoutLearnerChanges`). The 11 dev solves use aggregates (`COUNT_EQ(area)==1`, `RANK_DESC(area)==0`) and `x.twin.color`. |
| Existing binding tests pass | Met: 38/38. Four Milestone 2 expectations changed for real reasons: B now has the shared map catalog, Edit→Crop solves the outside-cue task without a binding, and repeated shapes now match by vote. |
| Hide smaller same-color → Overlay(Or) through search | Met. `RANK_DESC(x.area in Object where $.color == x.color) == 1` then `OVERLAY(Or)`, found from pairs alone. |
| Repeated-shape correspondence | Met (`RepeatedShapesMoveByVotedCorrespondence`). |
| dev 20–30, sealed 12–18 | Not met: dev 11, sealed 6. |
| ≥5 extra dev solves over Loop, 0 extra wrong | Not met: 1 exclusive solve, 0 wrong. |
| ≥70% generated recovery | Partly met: dev 58–63% (68–70% without the binding family), held-out 57–65%. |
| Loop families as adapters | Not done. |

## Findings

1. **More generality means more chance fits.** The general learner tests hundreds of hypotheses where the old one tested about seven. Several guards keep wrong answers at 0:
   - the frame gate;
   - the coordinate prior;
   - no cell-level arithmetic when the goal is constant per demo;
   - LOPO.

   The cost is abstention.
2. **Two-demo LOPO folds limit the generated benchmark, not ARC.** Most recovery misses are a correct main program that one fold ranks outside the top two. *Corrected in Milestone 5:* this report first called the folds the main bottleneck in general. Measured on dev, the gate rejected 1 correct program and 2 wrong ones, and 261 of 275 tasks had no fitting program at all. On ARC the bottleneck is coverage.
3. **Edit→Frame removes most of the need for bindings.** Acting before the frame keeps the input's information without a register. The arm differences on dev come only from `83eb0a57` (template stamping).
4. **ToolFinder:** 5,619 asks and 52 hits on dev D. It contributed no new solve. `84f2aca1` is solved as `x.container.area − 3`, which is correct on test but looks like a chance fit.
5. **Slack:** one non-monotonic step gave the same dev score with more states and changed `HideMarkersThenSlide` to a stranger program, so the default is 0.

## Next

- A learned atom prior across tasks, to fix fold ranking (tested and dropped in Milestone 5).
- Loop families as registry adapters, measured as union gain on a fresh holdout.
- A `World` that is shared or lighter, to cut the ToolFinder cost.
