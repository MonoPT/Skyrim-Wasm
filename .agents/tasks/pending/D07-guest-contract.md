# D07 · Test one fixed Wasmtime return through the reusable runner

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D03. Independent of upstream compilation.

**Outcome** — Exercise the exact scalar result needed for the first WASM integration without modifying the VM.

**Read first** — src/runtime/ from D03, tools/replay.cpp, tests/test_lab.py, xmake.lua

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Use a small self-authored WAT fixture exporting run with one i32 input and one i32 result. Ignore the input and return 41. The later adapter will supply 0 for the zero-argument Papyrus call.
- [ ] Use the existing test dependency to assemble the fixture in a temporary directory. Invoke the native runner and verify 0 produces 41. Keep the existing smoke test unchanged.
- [ ] Test a missing export, wrong signature, deliberate trap and fuel exhaustion. Apply a process timeout. Verify failure is reported without a successful comparison. Run the valid fixture again afterwards.
- [ ] Keep the tests in the normal suite. No game files, WASI grants or new compiler support. Run `just check`.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D12 can reuse the tested module. Record its creation command and SHA-256.

## Completion

Valid runs succeed before and after the negative cases. Each failure produces a nonzero result and a useful diagnostic. No timeout counts as a pass.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
