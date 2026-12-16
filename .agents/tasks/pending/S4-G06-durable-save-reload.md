# S4 / G06 · Durable continuation across save, exit, and reload

- **Priority:** P3 (closes Proposal I4 / S4 and Phase E G06; proves Proposal Pillar 2)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Persist a manually lowered two-stage guest continuation via SKSE co-save coordinated with OpenPapyrus's save/load/revert lifecycle.
  - In Skyrim, save at three points: (1) before submission, (2) while waiting on the suspended operation, and (3) after completion. Exit the game and reload each save twice.
  - Verify zero lost work, zero duplicate side effects, zero orphaned VM stacks, zero save deadlocks, and rejection of stale completions across reloads/generation changes.
  - Reject mismatched schema/module versions explicitly during pre-alpha development.
- **Established behavior to preserve:**
  - Never serialize Wasmtime native fibers, raw VM pointers, or runtime objects; persist only explicit serializable continuation frames, generation-tagged operation IDs, module checksums, and logical handles.
  - Follow OpenPapyrus quiescence/freeze rules and avoid the `BGSSaveLoadManager` / VM deadlock noted in `skyrim-rs`.
- **Explicit exclusions and dependencies:**
  - **Blocked on:** `S3-G04-G05` (P2) for end-to-end continuation execution and stack suspension.
  - Excludes automatic PEX-to-durable lowering (`S6`) and old-save migrations.
  - **Parallelism:**
    - **Immediate read-only probe (Parallel-safe):** Logging SKSE serialization and messaging callback ordering (`PreLoadGame`, `PostLoadGame`, `Save`, `Load`, `Revert`, `SaveLoadEvent`, `TESLoadGameEvent`) relative to OpenPapyrus `PrepareForSave`/`SaveGame`/`LoadGame` can be **batched into `G09` (P1) or `S3-G04-G05` (P2)'s game run**.
    - Once P2 unblocks P3, implementation can run **simultaneously with** `S9-G08` (P4 standalone compiler/tests) and `S8` (P5 Rust guest scaffolding).
    - Serialize `src/plugin/skse_entry.cpp` edits and MO2 launches with other Track A work.
- **Relevant files and evidence:**
  - [Main proposal §6 (I4), §8.3–8.4, §11 (S4)](../../../docs/proposals/README.md)
  - [Phase E G06 & Wine process-restart prototype](../../../docs/research/phase-e/README.md)
  - [OpenPapyrus save boundary notes](../../../docs/research/upstream/README.md#scheduling-and-persistence-risks)
  - [skyrim-rs save/load ordering notes](../../../docs/research/upstream/skyrim-rs.md#save-and-load-ordering) (behavioral reference only; MPL-2.0 Exhibit B — never copy code)

## Work

- [x] **Early probe (batched with G09 on 2026-12-15/16):** Captured SKSE callback order in `skyrimwasm.log`: `PostLoad (0)` -> `PostPostLoad (1)` -> `InputLoaded (6)` -> `DataLoaded (8)` (thread 15164/17596) -> `PreLoadGame (2)` -> `PostLoadGame (3)` -> `SaveGame (4)` (main thread).
- [ ] Confirm `S3-G04-G05` (P2) is complete, then move this task to `ongoing/`.
- [ ] Design bounded co-save record schema (format version, world generation, module SHA-256, logical resume label, typed locals/handle refs, pending operation state) and rejection rules.
- [ ] Wire SKSE serialization + save-barrier coordination with OpenPapyrus freeze/revert, plus unit tests for schema rejection, duplicate-completion rejection, and round-trip codec checks.
- [ ] Run in-game G06 matrix (save before, while waiting, and after completion; exit and reload each save twice), verify `skyrimwasm.log` and `Papyrus.0.log`, and update [Phase E table](../../../docs/research/phase-e/README.md).

## Decisions and handoff

- Open questions: Determine exact SKSE + OpenPapyrus save/load callback order from the early logging probe before designing the barrier.
- User decision, date and exact scope authorized: pending P2 and user start.
- Progress, blockers, remaining work and next action: Batch the read-only callback-order probe with P1/P2; hold full implementation until P2 closes.

## Completion

- Checks, results and limitations:
- Outcome and completion date:
