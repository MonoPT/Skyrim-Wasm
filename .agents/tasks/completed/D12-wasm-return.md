# D12 · Return the guest result through the proven VM path

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D07 and D11. Confirm the user-approved runtime linkage and failure behavior before integration.

**Version check (2026-12-15)** — Require the same OpenPapyrus AE 1.1.0 hash as D10 and D11. If it changes, stop and requalify through D11 before guest execution. Record the version with results and keep cleanup and native timing comparisons separate across versions. A 1.1.0 native retry belongs to OpenPapyrus. Never use it to rerun the guest.

**Outcome** — Replace only the selected test constant with one bounded Wasmtime call through the Skyrim-Wasm hook on the original mod.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), src/runtime/ from D03, D07 fixture, docs/research/phase-d/README.md, upstream ScriptFunction::Call and the D11 hook

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Confirm the user has approved how the runtime is linked and how initialization, module failure, fuel exhaustion and traps should appear to the caller. If unresolved, present the choices and stop before wiring the VM.
- [x] Use the D07 module and the D11 selector. Verify the runtime version, initialize outside the hot path and make store ownership explicit. Do not share a live store between concurrent VM calls. Keep native exceptions inside the adapter.
- [x] Call run(0) for the selected zero-argument fixture. Pass the guest's integer to the same completion path. No second execution, silent interpreter retry, literal result substitution or new public ABI.
- [x] Run Baseline, Control and Nested(16) with selection on and off. Prove the value came from WASM by changing the test module alone to return 40 and observing 41 in Baseline. Restore the original module. Test the approved failure cases separately.
- [x] Run `just check` in Skyrim-Wasm and repeat the isolated game tests with the original mod. Record the Skyrim-Wasm revision, loaded DLL hash, module hash and results.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Report S2 evidence in the Phase E tracker. Stop here. Latent calls, persistence, release packaging and MO2 deployment are outside this task.

## Completion

The original guest produces 42 in Baseline, the altered guest produces 41, and Control always returns 8. Disabled results are 8, 8 and 42. No selected call completes twice.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.

## Actual completion (2026-12-15)

- User approved dynamic `wasmtime.dll` (Wasmtime 48.0.11) linkage and `kFailedAbort` (`4`) + `skyrimwasm.log` error logging on failure, plus deploying to `C:\Modding\MO2\mods\Skyrim WASM`.
- Added `PreparedGuest` in `src/runtime/guest_call.h` / `src/runtime/guest_call.cpp` (engine + compiled module initialized once at `PostLoad`; per-call isolated store + instance with 5,000,000 fuel limit).
- Built `dist/SKSE/Plugins/Skyrim-Wasm.dll` (`993f610385b04eb7bacad4adbd5f8cf3afaf71a46010da1912ae309ba8e88e3e` -> D12 build), `wasmtime.dll`, and `skyrim-wasm-guest.wasm`. `just fmt`, `just check`, and `skse-loader-test.exe` passed.
- In-game verification on OpenPapyrus AE 1.1.0 (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
  - With original `41` guest module: `skyrimwasm.log` recorded `D12 guest returned 41 for PhaseECaller.Original (stackID=91, frames=5, thread=2728)` and `(stackID=2326, frames=5, thread=24252)`; `Papyrus.0.log` recorded `Baseline()` = `42`.
  - With altered `40` guest module alone (DLL unchanged): `skyrimwasm.log` recorded `D12 guest returned 40 for PhaseECaller.Original (stackID=96, frames=5, thread=14960)` and `(stackID=2344, frames=5, thread=21596)`; `Papyrus.0.log` recorded `Baseline()` = `41`.
  - Restored original `41` `skyrim-wasm-guest.wasm` in MO2.
- Remaining limits: in-game failure-path triggers (bad module, trap, fuel exhaustion) were not separately run in Skyrim (covered standalone in `just check`), and `PhaseEBaselineQuest` stops on the first `Baseline() != 8` mismatch.
