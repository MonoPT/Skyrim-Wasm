# D11 · Prove the VM returns a selected integer exactly once

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D10 and an explicitly authorized fixture-only behavior change in the disposable fork.

**Outcome** — Make Baseline return 42 through the existing VM completion path. Preserve the control and all other calls.

**Read first** — Upstream src/engine/BSScript/Internal/ScriptFunction.cpp and VirtualMachine.cpp, docs/research/upstream/README.md

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Trace AttemptFunctionCall through PushFrame, ScriptFunction::Call, kCompleted and AttemptFunctionReturn at the recorded revision. Confirm the typed return slot and frame owner before editing.
- [ ] In the test build only, after the existing stack validation and before kSetupForVM, use D10's predicate. For that one match write the integer 41 to the verified return slot and report kCompleted. Follow the fork's DIVERGENCE convention including the engine and root README entries.
- [ ] Do not pop a frame or call AttemptFunctionReturn manually. Preserve unmatched paths exactly. No Wasmtime, retries, save changes or runtime-wide hooks.
- [ ] Build and run the D09 sequence twice with selection enabled and disabled. Record frame depth before and after each call, destination assignment and the next instruction. Stop on a mismatch.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D12 may replace only the tested constant. Record the fork revision and preserve the disabled baseline.

## Completion

Enabled results are 42, 8 and 42. Disabled results are 8, 8 and 42. One assignment, one resumption and no frame growth occur per selected call.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
