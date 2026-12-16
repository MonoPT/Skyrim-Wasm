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

- [x] Move this task to `ongoing/` when work begins and record the baseline environment (Skyrim 1.6.1170.0, SKSE 2.2.6, OpenPapyrus AE 1.1.0 SHA-256 `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`).
- [x] Design the minimal benchmark quest/caller and in-plugin timing instrumentation (`PreparedGuest::invokeTimed` + `SKYRIM_WASM_G09` 50-sample histogram logging + SKSE callback-order logging for `S4-G06`).
- [x] Build, run `just check`, deploy to MO2 (`just dist` / `just deploy`), and capture warmed-up multi-sample runs in Skyrim (both WASM ON and OpenPapyrus interpreter baseline).
- [x] Record raw results and summary statistics under [docs/benchmarks/g09-in-game-benchmark.md](../../../docs/benchmarks/g09-in-game-benchmark.md) and update [Phase E table](../../../docs/research/phase-e/README.md).
- [x] Verify outcomes, run `just fmt` and `just check`, and update this record and `phase-e.md`.

## Decisions and handoff

- Open questions: none.
- User decision, date and exact scope authorized: User requested G09 timing active by default during development (2026-12-15/16) and ran both WASM and interpreter-only passes in Skyrim.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, and `git diff --check docs/ .agents/` passed. In Skyrim, `Probe.Sum(1000)` (100 calls) dropped from `48 ms` to `<= 16 ms` and `Probe.Sum(10000)` (50 calls) from `208 ms` to `<= 16 ms` (`7.4 µs` total median, `1.4 µs` store+instantiation). Note: `Utility.GetCurrentRealTime()` quantizes to ~16 ms frames, so sub-frame workloads (`Affine(16)`, `Sum(0)`, `Sum(10)`, `Sum(100)`) all read ~16 ms in Papyrus while `skyrimwasm.log` captured nanosecond WASM histograms.
- Outcome and completion date: Passed G09 on 2026-12-16.
