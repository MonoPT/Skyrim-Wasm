# D12 · Return the guest result through the proven VM path

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D07 and D11. Confirm the user-approved runtime linkage and failure behavior before integration.

**Version check (2026-12-15)** — Require the same OpenPapyrus AE 1.1.0 hash as D10 and D11. If it changes, stop and requalify through D11 before guest execution. Record the version with results and keep cleanup and native timing comparisons separate across versions. A 1.1.0 native retry belongs to OpenPapyrus. Never use it to rerun the guest.

**Outcome** — Replace only the selected test constant with one bounded Wasmtime call through the Skyrim-Wasm hook on the original mod.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), src/runtime/ from D03, D07 fixture, docs/research/phase-d/README.md, upstream ScriptFunction::Call and the D11 hook

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Confirm the user has approved how the runtime is linked and how initialization, module failure, fuel exhaustion and traps should appear to the caller. If unresolved, present the choices and stop before wiring the VM.
- [ ] Use the D07 module and the D11 selector. Verify the runtime version, initialize outside the hot path and make store ownership explicit. Do not share a live store between concurrent VM calls. Keep native exceptions inside the adapter.
- [ ] Call run(0) for the selected zero-argument fixture. Pass the guest's integer to the same completion path. No second execution, silent interpreter retry, literal result substitution or new public ABI.
- [ ] Run Baseline, Control and Nested(16) with selection on and off. Prove the value came from WASM by changing the test module alone to return 40 and observing 41 in Baseline. Restore the original module. Test the approved failure cases separately.
- [ ] Run `just check` in Skyrim-Wasm and repeat the isolated game tests with the original mod. Record the Skyrim-Wasm revision, loaded DLL hash, module hash and results.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Report S2 evidence in the Phase E tracker. Stop here. Latent calls, persistence, release packaging and MO2 deployment are outside this task.

## Completion

The original guest produces 42 in Baseline, the altered guest produces 41, and Control always returns 8. Disabled results are 8, 8 and 42. No selected call completes twice.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
