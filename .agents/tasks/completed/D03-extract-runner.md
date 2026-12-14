# D03 · Separate the guest call from the command line

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01. No game or Caprica required.

**Outcome** — Make the existing single-i32 Wasmtime call reusable from C++. Preserve the replay CLI and its errors.

**Read first** — tools/replay.cpp, xmake.lua, scripts/recipes.ps1, tests/test_lab.py, docs/research/phase-a/README.md (R06)

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Run `just test-compatibility` first. Locate the module creation, owned store, export lookup and invocation in tools/replay.cpp.
- [x] Move only that path to a small C++ source and header in src/runtime/. Let the caller supply module bytes and a signed 32-bit input. Keep file parsing, smoke input, reports and exit codes in the CLI.
- [x] Keep initialization order, fuel, limits and failure propagation unchanged. Keep one owner per store. Release handles in the correct order. Do not introduce global caches, SKSE headers or a public DLL interface.
- [x] Include the new source in both Xmake build paths. Extend the existing format and analysis lists to cover the new files, including headers where appropriate.
- [x] Run `just fmt`, `just check` and `just test-compatibility`. On Linux also run `just cross`. Record any unavailable platform check.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed D01 evidence. Before edits, `just test-compatibility` exited 0 on Windows: Sum 324, Affine 2,002. Reviewed the CLI and R06 ownership notes. The CLI initializes before parsing case rows and shares one instance across all rows; preserve that state and error order. Preserve existing pending work at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local changes.
- Saved the original Windows runner and its DLL under ignored `build/` for a before/after comparison. The old smoke passed.
- Extracted `skyrim_wasm::runtime::GuestCall` in `src/runtime/guest_call.h` and `src/runtime/guest_call.cpp`. Construction borrows bytes; `invoke(int32_t)` runs the export in the owned instance. CLI input/output stays in `tools/replay.cpp`. Updated both build paths and format/analysis coverage. Reviewed the README and justfile; no command or artifact changes are needed.
- Windows formatting, static analysis, compile/link, smoke, and compatibility passed. Compared old and new CLI exit codes, stdout and stderr for 17 cases, including state shared across rows, signed integer boundaries, invalid input, wrong exports and results, initialization and call traps, fuel exhaustion, and initialization before case parsing. All matched exactly.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D07 can use `skyrim_wasm::runtime::GuestCall` from `src/runtime/guest_call.h`, implemented in `src/runtime/guest_call.cpp`. Construct with `std::span<const uint8_t>` of module bytes and call `invoke(int32_t)`. The bytes are borrowed during construction only. One object owns the store and instance; calls reuse that instance without retaining the caller's input buffer.

## Completion

The same CLI accepts the same inputs and rejects the same failures. Smoke returns 42. The 324 and 2,002 comparisons still pass. The reusable code has no filesystem or console dependencies.

Completed 2026-12-14 on Windows at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local worktree changes. `just fmt`, `just check`, `just test-compatibility` and Git whitespace checks passed. Smoke checked 41 → 42; native comparisons matched Sum 324 and Affine 2,002. Reviewed the diff and confirmed the saved baseline binary is under ignored `build/`. Linux and `just cross` were not run on this Windows machine. No mod staged or deployed and no game VM tested.
