# Minimal in-game workload benchmark (WASM vs. OpenPapyrus interpreter)

- Started: 2026-12-18 / Last updated: 2026-12-18
- Requested outcome and acceptance criteria:
  - Measure real in-game execution time of a small Papyrus benchmark script covering **math, arrays, strings, property reads/writes, and native calls** in the minimal Skyrim AE `1.6.1170` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` setup.
  - Compare Skyrim-Wasm (`skyrimwasm.log` nanosecond histograms + in-game totals) against the OpenPapyrus interpreter baseline.
  - Record raw numbers, sample counts, and environment under `docs/benchmarks/`.
- Established behavior to preserve:
  - Existing `G09` timing and `Probe` checks stay intact.
  - Do not modify or break the 1,512-plugin profile.
- Explicit exclusions and dependencies:
  - Requires Skyrim AE `1.6.1170` launch by the user in the minimal test profile.
  - Standalone offline benchmark tracked separately in `.agents/tasks/pending/bench-standalone-workloads.md`.
- Relevant files and evidence:
  - `src/plugin/skse_entry.cpp`
  - `docs/benchmarks/g09-in-game-benchmark.md`

## Work

- [x] Record baseline and scope
- [x] Inspect existing minimal test mod / Papyrus compiler setup (`PapyrusCompiler.exe` with `COMPLUS_Version=v4.0.30319`, stubs from `build/g09-bench/stubs`)
- [x] Write benchmark script (`build/bench-workloads/BenchWorkloads.psc` + `PhaseEBaselineQuest.psc`)
- [x] Compile `.pex` (0 errors, 0 warnings) and stage in `Data\Scripts\`
- [ ] Run in Skyrim (WASM ON and OpenPapyrus baseline) and record results under `docs/benchmarks/`

## Decisions and handoff

- User chose option 1 on 2026-12-18 (with option 2 queued as pending).
- Compiled and staged `BenchWorkloads.pex` (2,257 bytes) and `PhaseEBaselineQuest.pex` (3,633 bytes) into `C:\Program Files (x86)\Steam\steamapps\common\Skyrim Special Edition\Data\Scripts\`.
- Workloads (50 calls each after warmup):
  1. `MathLoop(10000)` — pure integer arithmetic loop
  2. `ArrayFillSum(20)` — allocates `Int[100]`, fills and sums 20 times
  3. `StringConcatLoop(200)` — string concat loop (reset every 32 chars)
  4. `PropReadWriteLoop(Self, 1000)` — reads/writes `BenchCounter` auto-property on `self`
  5. `NativeCallLoop(100)` — calls `Utility.GetCurrentRealTime()` 100 times
- Next action: User runs the minimal Skyrim profile with `Skyrim WASM` enabled (and then disabled for the OpenPapyrus baseline); check `Papyrus.0.log` (`[Bench]`) and `skyrimwasm.log` (`G09`).

## Completion

- Pending
