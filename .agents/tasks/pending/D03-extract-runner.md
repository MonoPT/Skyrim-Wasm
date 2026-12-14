# D03 · Separate the guest call from the command line

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01. No game or Caprica required.

**Outcome** — Make the existing single-i32 Wasmtime call reusable from C++. Preserve the replay CLI and its errors.

**Read first** — tools/replay.cpp, xmake.lua, scripts/recipes.ps1, tests/test_lab.py, docs/research/phase-a/README.md (R06)

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Run `just test-compatibility` first. Locate the module creation, owned store, export lookup and invocation in tools/replay.cpp.
- [ ] Move only that path to a small C++ source and header in src/runtime/. Let the caller supply module bytes and a signed 32-bit input. Keep file parsing, smoke input, reports and exit codes in the CLI.
- [ ] Keep initialization order, fuel, limits and failure propagation unchanged. Keep one owner per store. Release handles in the correct order. Do not introduce global caches, SKSE headers or a public DLL interface.
- [ ] Include the new source in both Xmake build paths. Extend the existing format and analysis lists to cover the new files, including headers where appropriate.
- [ ] Run `just fmt`, `just check` and `just test-compatibility`. On Linux also run `just cross`. Record any unavailable platform check.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D07 can test the extracted boundary. Record the exact source paths and entry point.

## Completion

The same CLI accepts the same inputs and rejects the same failures. Smoke returns 42. The 324 and 2,002 comparisons still pass. The reusable code has no filesystem or console dependencies.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
