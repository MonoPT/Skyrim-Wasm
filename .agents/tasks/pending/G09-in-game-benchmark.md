# G09 · In-game performance benchmark (WASM vs. OpenPapyrus interpreter)

- **Priority:** P1 (next up; closes Proposal I5 / S5 timing evidence and Phase E G09)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Measure steady-state in-game execution time of `Probe.Affine` (53 bytes) and `Probe.Sum` (89 bytes) across varied loop sizes (for example `N = 0, 10, 100, 1000, 10000`) with Skyrim-Wasm enabled versus OpenPapyrus AE 1.1.0 interpreter alone.
  - Separate per-call `PreparedGuest::invoke()` store/instance creation overhead from WASM execution time.
  - Record sample counts, median, p95, p99, stalls/queue depth if measurable, and game/runtime/CPU configuration in `docs/benchmarks/`.
  - Determine whether per-call `wasmtime_store_t` instantiation needs pooling/reuse and which PEX function shapes `S9-G08` should auto-select.
- **Established behavior to preserve:**
  - All existing D10–D12 and G07 behaviors (`PhaseECaller.Baseline()` / `Control()` / `Nested(16)` returning `8, 8, 42`, `Probe.Sum` and `Probe.Affine` parity, and fallback for `Probe.Divide` / `Probe.Indirect`).
  - Keep standalone tools and tests (`just check`, `skse-loader-test.exe`) green without requiring Skyrim.
- **Explicit exclusions and dependencies:**
  - Prerequisites: Done (`D12`, `G07`, `R22`, `F08`, `F09`).
  - Excludes store-pooling optimizations or general script selection changes in this task (measure baseline first; feed findings into `S9-G08`).
  - **Parallelism:**
    - Can run **simultaneously with** `S3-G04-G05` Phase 1 (read-only PDB/source audit), `S9-G08` standalone `src/runtime/pex_translator.*` + `tests/translator.cpp` work, and `doc-status-cleanup.md`.
    - Must **serialize** `src/plugin/skse_entry.cpp` edits and MO2 game launches with other plugin tasks.
    - Optionally batch `S4-G06`'s read-only SKSE save/load callback-order logging probe into the same Skyrim launch.
- **Relevant files and evidence:**
  - [Main proposal §13.2](../../../docs/proposals/README.md#L560-L566)
  - [Phase E validation table](../../../docs/research/phase-e/README.md#L86-L101)
  - `src/plugin/skse_entry.cpp`, `src/runtime/guest_call.h`, `src/runtime/guest_call.cpp`, `docs/research/phase-b/Probe.psc`

## Work

- [ ] Move this task to `ongoing/` when work begins and record the baseline environment (CPU, Skyrim 1.6.1170.0, SKSE 2.2.6, OpenPapyrus AE 1.1.0 SHA-256 `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`).
- [ ] Design the minimal benchmark quest/caller and in-plugin timing instrumentation (measuring store creation + instantiation vs. call execution vs. total hook wall time, plus interpreter-only baseline with hook translation disabled).
- [ ] Build, run `just check`, deploy to MO2 (`just dist` / `just deploy`), and capture warmed-up multi-sample runs in Skyrim (batch `S4-G06` read-only callback-order logging if approved).
- [ ] Record raw results and summary statistics (sample counts, median, p95, p99, frame-time notes) under `docs/benchmarks/` and update [Phase E table](../../../docs/research/phase-e/README.md).
- [ ] Verify outcomes, run `just fmt` and `just check`, and update this record and `phase-e.md`.

## Decisions and handoff

- Open questions: none yet; check with the user before altering existing `Probe.psc` or `PhaseEBaselineQuest.psc` behavior in MO2.
- User decision, date and exact scope authorized: pending start.
- Progress, blockers, remaining work and next action: Ready to start immediately as Track A P1.

## Completion

- Checks, results and limitations:
- Outcome and completion date:
