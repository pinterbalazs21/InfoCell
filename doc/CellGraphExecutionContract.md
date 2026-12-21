# CellGraph Execution Contract

## Scene Versions and Memory Scopes

- `Input` (`Env.input`): immutable initial observation. Writes to `Env.input` or any cell whose `sceneOwner == Env.input` fail (`isInputCell`).
- `Scene@0`, `Scene@1`, ... (`Env.scene`): active scene version (`arena.sceneVersion()`). Each scene replacement (`loadGrid`, `loadString`, `CropToCell`, `OverlayPanels`, `StampAtAnchor`, `FillRegionFromSeed`, or `FOR` with `refreshScene = true`) creates a new scene cell and increments `sceneVersion`.
- `Env`: persistent working memory (`reg0`, `reg1`, `map0`, etc.) surviving scene replacements.

## Perceptual Cell Invalidation

- Rollback restores the checkpoint's scene version, pixel epoch and percept validity. It discards speculative relation columns until the next read. Rolling back an inner checkpoint keeps the outer journal active.
- Editing ownership, membership, geometry or background invalidates cached relation frames in the edited snapshot. Pixel color edits invalidate color-dependent columns.

- `loadGrid(..., enrich = true)` and `enrichGridPercepts(...)` produce valid perceptual cells (`Object`, `Hole`, `Panel`, `Pair`) and set `perceptsValid() == true`.
- In-place `Pixel.color` mutations increment `m_gridPixelEpoch` and set `perceptsValid() == false`. Existing `Object`/`Hole` cells remain readable as pre-mutation snapshots until a scene refresh (`refreshScene = true` or `loadGrid`).
- Derived bridge slots (`bridgeColor`, `rowBridge`, `columnBridge`, `diagonalBridge`, `antiDiagonalBridge`) are computed lazily on demand and cached per `(gridCell, sceneVersion, gridPixelEpoch)`. They do not mutate `CellRecord.slots`, `mutationEpoch()`, `stateHash()`, or `structurallyEqual()`.

## `FOR` Semantics

| Property | Snapshot (`StrictConflictFree`, `BySlotAsc`, `BySlotDesc`) | Sequential (`Sequential`, `SequentialDesc`) |
| :--- | :--- | :--- |
| Query version | Active scope at loop entry | Active scope at loop entry |
| Read version | Frozen pre-loop snapshot per iteration | Live arena after prior iteration |
| Write policy | Buffered per-iteration `m_writes` + `SnapshotCollector` map writes | Immediate in-place writes |
| Conflict policy | `StrictConflictFree` rejects disagreeing explicit writes (including no-op writes); `BySlot*` last-writer-wins | Deterministic in-order |
| Nested isolation | Outer write log is saved/paused across nested snapshot `FOR`, then merged writes propagate to outer log | Direct |
| Refresh behavior | If `refreshScene == true` and `mergedSlots` non-empty, re-parses active grid with stored `parseMode` and `forcedBg` | Per-op |

## `REPEAT` and `OverlayPanels`

- `REPEAT(maxSteps <= 0)` derives its upper bound from the active grid: `min(256, max(1, max(w, h) * 2 + 2))`. Positive `maxSteps` is an explicit bound.
- `OverlayPanels(reduction, e1=transparentBg, e2=outputBg, overlap)` separates transparency (`e1`, `-1` = grid `bg`), output canvas fill (`e2`, `-1` = `transparentBg`), and multi-panel overlap precedence (`First`, `Last`, `ConflictFail`).

## Search accounting

The state budget applies per background and per refit. `background_attempts` counts full searches. Main states, candidates and induction counts span both backgrounds. Fold states and candidates are separate. Execution counters and timings include refits. Peak size and depth use maxima. LOPO decisions, errors and winning programs describe the selected background only.

## Kernel vs. Domain Adapters

- **Execution kernel (`isKernelOp`):** `SEQ`, `SET`, `ERASE`, `MAP_SET`, `IF`, `FOR`, `REPEAT` (with expressions `GET`, `HAS`, `NEW`, `UNIQUE`, `UNIQUE_VALUE`, `COMPARE`, `ARITHMETIC`).
- **Domain adapter registry (`domainAdapters` / `findDomainAdapter`):** `Crop`, `Step`, `Overlay`, `Stamp`, `RegionFill` (`grid`), `StringAppend`, `StringReplace` (`string`). Each declares `inputTypes`, `outputTypes`, `preconditions`, `observableEffects`, `replacesScene`, `snapshotSafe`, `baseCost`, and an optional `decompose` hook.
