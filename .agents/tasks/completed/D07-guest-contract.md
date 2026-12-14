# D07 · Test one fixed Wasmtime return through the reusable runner

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D03. Standalone. The original OpenPapyrus mod is required only for game tests.

**Outcome** — Exercise the exact scalar result needed for the first WASM integration without modifying the VM.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), src/runtime/ from D03, tools/replay.cpp, tests/test_lab.py, xmake.lua

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Use a small self-authored WAT fixture exporting run with one i32 input and one i32 result. Ignore the input and return 41. The later adapter will supply 0 for the zero-argument Papyrus call.
- [x] Use the existing test dependency to assemble the fixture in a temporary directory. Invoke the native runner and verify 0 produces 41. Keep the existing smoke test unchanged.
- [x] Test a missing export, wrong signature, deliberate trap and fuel exhaustion. Apply a process timeout. Verify failure is reported without a successful comparison. Run the valid fixture again afterwards.
- [x] Keep the tests in the normal suite. No game files, WASI grants or new compiler support. Run `just check`.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed [D03](../completed/D03-extract-runner.md) verified the reusable runner, including unchanged CLI behavior on Windows. The normal suite builds the runner before discovering `tests/test_lab.py`; CI already runs this suite on Windows and Linux. Preserve the runner, smoke test and unrelated local changes. Next: capture the baseline, then add coverage for the fixed result and four failures.

- Baseline `just check` passed on Windows with the native smoke, both compatibility comparisons and 12 Python tests. Added `tests/fixtures/fixed_return.wat` and a regression in the existing suite; the native runner and smoke are unchanged. Updated the setup guide. Next: verify focused and full checks, review the diff, and record the module digest.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D12 can reuse [the tested WAT source](../../../tests/fixtures/fixed_return.wat). From the repository root, after `just setup` and `just build`, assemble it with the existing uv-managed virtual environment on Windows:

```sh
.tools/dev/Scripts/python.exe -B -c "from pathlib import Path; import hashlib, wasmtime; module = Path('build/fixed_return.wasm'); module.write_bytes(wasmtime.wat2wasm(Path('tests/fixtures/fixed_return.wat').read_text(encoding='utf-8'))); print(hashlib.sha256(module.read_bytes()).hexdigest())"
```

The generated module stays under ignored `build/`. SHA-256: `e0e4a1b00fc22d0b82b267436144e33d321c26b2cb618f6c9e22383471262a1d`.

## Completion

Valid runs succeed before and after the negative cases. Each failure produces a nonzero result and a useful diagnostic. No timeout counts as a pass.

Completed 2026-12-14 on Windows at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local worktree changes. Used Wasmtime Python 48.0.0 to assemble the fixtures and Wasmtime C API 48.0.11 in the native runner.

- The focused `test_fixed_guest_contract` passed. Input 0 matched 41 before and after the negative cases. Missing export, wrong result type, deliberate trap and fuel exhaustion each exited nonzero with the expected diagnostic and empty stdout. No invocation timed out.
- `just check` passed: formatting, static analysis, build, existing native smoke, isolation checks, Sum (324) and Affine (2,002) native comparisons, and all 13 Python tests. `git diff --check` passed.
- Reviewed the diff and confirmed the existing smoke, runner, recipes and CI wiring are unchanged. The setup guide describes the added coverage. No Linux or game VM checks were run. No game files, WASI grants or new compiler support were used. No mod staged or deployed to MO2.
