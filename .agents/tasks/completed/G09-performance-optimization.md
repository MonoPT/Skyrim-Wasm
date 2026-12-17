# G09 · Performance optimization (filtered host imports + direct tasklet dispatch)

- Started / last updated: 2026-12-17
- Requested outcome and acceptance criteria:
  - Reduce per-call Wasmtime store instantiation overhead and eliminate unnecessary 1-frame `RunMainThreadTask` (`AddTask`) waits for thread-safe getters and `CanBeCalledFromTasklets()` native functions.
  - Verify via `just fmt`, `just check`, and an in-game run (`skyrimwasm.log` `G09` timings + *Elephant's Script Latency Tester*) against the pre-optimization baseline.
- Established behavior to preserve:
  - Main-thread-only native functions (`!fn->CanBeCalledFromTasklets()`) still dispatch via `RunMainThreadTask`.
  - World-epoch safety (`ctx->epoch == g_world_epoch.load(...)`) preserved in `RunDirectTask`.
  - All 20 translated game/mod functions execute with zero runtime errors/traps.
- Explicit exclusions and dependencies:
  - No `Skyrim-Wasm.ini` hot-reload toggle (user declined).
  - Depends on Skyrim AE `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` in-game run.
- Relevant files and evidence:
  - `src/runtime/guest_call.cpp`
  - `src/plugin/skse_entry.cpp`
  - `docs/benchmarks/elephant-slt-2026-12-17.md`

## Work

- [x] Record baseline and scope (`Quest.GetStageDone` `n=50`: `med_store_ns=104,300`, `med_exec_ns=16,544,100`; Elephant SLT `~48 ms`)
- [x] Complete authorized changes (`imported_env_names` linker filtering/bypass in `guest_call.cpp`; `RunDirectTask` + `CanBeCalledFromTasklets()` check in `skse_entry.cpp`)
- [x] Verify outcomes and review diff (`just fmt`, `just check`, `just dist`, `just deploy`, and in-game `skyrimwasm.log` + Elephant SLT)

## Decisions and handoff

- User authorized moving to `#2 Performance` and testing the deployed build in-game (`47-48` ms reported).

## Completion

- Checks, results and limitations:
  - `just fmt` + `just check`: `clang-tidy` passed on 5 files, 3/3 C++ tests passed (`selection-tests/selector`, `replay/smoke`, `translator-tests/translator`), 17/17 Python tests passed.
  - In-game verification (`skyrimwasm.log`, 164 lines): 20 functions translated and cached with 0 runtime errors/traps.
  - `G09 Quest.GetStageDone(1000) n=50`: `med_store_ns=7,900 ns` (down from `104,300 ns`, ~13.2x faster), `med_exec_ns=700 ns` (down from `16,544,100 ns`, ~23,600x faster), `med_total_ns=9,500 ns` (down from `16,656,300 ns`, ~1,753x faster), `p95_total_ns=13,500 ns`, `p99_total_ns=49,600 ns`.
  - *Elephant's Script Latency Tester*: `47-48 ms` (vs. `48 ms` OpenPapyrus baseline).
  - Limitation: Most of the 20 translated functions are startup/menu/event handlers; Elephant SLT's own `Utility.Wait` loop remains Papyrus frame-bound.
- Outcome and completion date: Completed 2026-12-17.
