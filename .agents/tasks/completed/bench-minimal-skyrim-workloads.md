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
- [x] Compile `.pex` (0 errors, 0 warnings) and stage in `C:\Modding\MO2\mods\Skyrim WASM\Scripts\`
- [x] Run in Skyrim (WASM ON and OpenPapyrus baseline) and record results under `docs/benchmarks/`

## Decisions and handoff

- User chose option 1 on 2026-12-18 (with option 2 queued as pending).
- Updated 2026-12-19: Moved all 5 benchmark loops directly into `PhaseEBaselineQuest.OnInit()` so each workload enters at `frames=2, tasklet=1, has_caller=1` and runs through `G08` WASM (verified in `skyrimwasm.log`).
- Captured WASM ON (`bEnabled=1`) and OpenPapyrus baseline (`bEnabled=0` via `Skyrim-Wasm.ini`), removed temporary `Skyrim-Wasm.ini`, and recorded results in `docs/benchmarks/minimal-workloads-2026-12-19.md`.

## Completion

- Completed: 2026-12-19
- Checks: `Papyrus.0.log` (`[Bench]`) + `skyrimwasm.log` (`G08` + `G09` histograms) for both `bEnabled=1` and `bEnabled=0`.
- Follow-up: Standalone offline benchmark remains queued in `.agents/tasks/pending/bench-standalone-workloads.md`.
