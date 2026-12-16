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

- [x] **Early probe (batched with G09 on 2026-12-15/16):** Captured SKSE callback order in `skyrimwasm.log`: `PostLoad (0)` -> `PostPostLoad (1)` -> `InputLoaded (6)` -> `DataLoaded (8)` -> `PreLoadGame (2)` -> `DropAllRunningData` -> `SKSE Revert` -> `LoadGame` -> `SKSE Load` -> `PostLoadGame (3)` -> `SaveGame (4)`.
- [x] Confirmed `G04` passed and moved this task to `ongoing/`.
- [x] Designed bounded co-save record schema (`DurableTaskStore` in `src/plugin/durable_store.h`: version `1`, `kModuleSchemaHash`, `next_task_id`, `DurableTaskRecord` with `consumed` at-most-once flag) and rejection rules.
- [x] Wired `SKSESerializationInterface` (`Revert`/`Save`/`Load`) in `src/plugin/skse_entry.cpp` + `skse_abi.h`, plus unit tests in `tests/selection.cpp` (round-trip, at-most-once consumption, schema-version mismatch, truncated record rejection).
- [x] Ran in-game G06 matrix (`g06_before`, `g06_waiting`, `g06_after`, full exit, two reloads of `g06_waiting` returning `55` once per timeline, zero duplicate effects), and updated [Phase E table](../../../docs/research/phase-e/README.md).

## Decisions and handoff

- Open questions: none.
- User decision, date and exact scope authorized: User authorized P3 (`S4-G06`) on 2026-12-16.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy`, and `git diff --check docs/ .agents/` passed. In Skyrim, `g06_waiting` reloaded twice after process exit completed `Probe.DurableFinish(1) -> 55` once per timeline; `g06_after` restored 1 consumed task with 0 re-executions; `g06_before` restored 0 tasks.
- Outcome and completion date: Passed G06 on 2026-12-16.
