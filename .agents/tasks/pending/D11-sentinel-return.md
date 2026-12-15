# D11 · Prove the VM returns a selected integer exactly once

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D10 and an explicitly authorized fixture-only behavior change through the Skyrim-Wasm hook on the same original DLL.

**Version check (2026-12-15)** — Compare the loaded OpenPapyrus AE 1.1.0 hash with the successful D10 run before any return change. On drift, stop and repeat binary qualification and observation under D10. In 1.1.0 the dispatcher changed around the call. Verify the selected non-native tasklet reaches the expected branch and the VM alone handles completion.

**Outcome** — Make Baseline return 42 through the existing VM completion path. Preserve the control and all other calls.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), Upstream src/engine/BSScript/Internal/ScriptFunction.cpp and VirtualMachine.cpp, docs/research/upstream/README.md

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Trace AttemptFunctionCall through PushFrame, ScriptFunction::Call, kCompleted and AttemptFunctionReturn at the recorded revision. Confirm the typed return slot and frame owner before editing.
- [ ] Verify the hook preserves stack validation and runs before kSetupForVM in the shipped binary. Stop if unproven. Use D10's predicate. For that one match write the integer 41 to the verified return slot and report kCompleted. Do not execute the original body for that match.
- [ ] Do not pop a frame or call AttemptFunctionReturn manually. Preserve unmatched paths exactly. No Wasmtime, retries, save changes or runtime-wide hooks.
- [ ] Build only Skyrim-Wasm and run the Baseline, Control and Nested(16) sequence twice with selection enabled and disabled. Record frame depth before and after each call, destination assignment and the next instruction. Stop on a mismatch.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D12 may replace only the tested constant. Record the Skyrim-Wasm revision and original DLL hash and preserve the disabled baseline.

## Completion

Enabled results are 42, 8 and 42. Disabled results are 8, 8 and 42. One assignment, one resumption and no frame growth occur per selected call.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
