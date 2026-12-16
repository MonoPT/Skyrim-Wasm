# G12 · Sustained stress, memory, and trap-recovery verification

- **Priority:** Next (closes Phase E G12)
- **Started / last updated:** 2026-12-16 (ongoing)
- **Requested outcome and acceptance criteria:**
  - Run a sustained mixed workload in Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0:
    - Sync PEX burst (`2,000` `Probe.Sum(500)` + `1,000` `G08Math.WeightedSum(1.5, 0.5, 20)`).
    - In-game Wasmtime trap (`Probe.TrapTest`) aborting cleanly via `kCallResultFailedAbort` followed by normal `Probe.Sum(10)` / `Probe.Affine(16)` recovery.
    - Async native/latent + Rust guest burst (`Probe.LatentRead` + `Probe.RustGuest` + concurrent `OnUpdate`).
    - Optional mid-async `SaveGame` check (`Probe.LatentCancel` + F5 QuickSave).
  - Track process `WorkingSetSize` / `PrivateUsage` (`K32GetProcessMemoryInfo`) before, during, and after drain, plus frame-time / elapsed-time summary in `skyrimwasm.log` and `Papyrus.0.log`.
- **Established behavior to preserve:**
  - All `G01–G09` and `S8` checks remain intact.

## Work

- [x] Added `kG12TrapWasm` (`Probe.TrapTest`) and `K32GetProcessMemoryInfo` memory reporting (`Probe.MemMark`) in `src/plugin/skse_entry.cpp`, and removed `tid == g_main_thread_id` check from `G04NativeReadTask::Run()` (Option 1).
- [x] Built `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy`, and compiled `build/g12-test/` Papyrus stress suite.
- [x] Ran G12 sweep in Skyrim (`7.32 s`), verified `skyrimwasm.log` (`resumed=20 aborted=0 ok1=20 ok0=0`, `4725.03 -> 4725.15 -> 4725.15 -> 4737.52 MB`) and `Papyrus.0.log` (`sumLast=124750`, `wsLast=50.0`, `trapVal=0 afterSum=45 afterAffine=41`, `latentOk=10/10 rustOk=10/10`, `CONCURRENT_UPDATE_OK`), and updated [Phase E table](../../../docs/research/phase-e/README.md).

## Decisions and handoff

- **User decision (2026-12-16):** Approved Option 1 — remove `tid == g_main_thread_id` check from `G04NativeReadTask::Run()` so `SKSETaskInterface::AddTask` executes on any Skyrim-authorized task thread, checking only `epoch_ok`.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `just fmt`, `just check`, `just dist`, `just deploy`, and `git diff --check docs/ .agents/` passed. All 3 G12 bursts passed in Skyrim.
- Outcome and completion date: Passed G12 on 2026-12-16.
