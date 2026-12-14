# D01 · Verify the Windows checkout

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — None. Start here.

**Outcome** — Establish what already works on this machine. Only update this record.

**Read first** — README.md, docs/development/setup.md, xmake.lua

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Confirm you are in the local Skyrim-Wasm checkout on the user's Windows machine. In an x64 Visual Studio developer shell, run `git status --short` and `git rev-parse HEAD`. Preserve existing changes.
- [x] Run `just doctor`, `just setup` and `just check` at the repository root. Setup writes verified dependencies under .tools. Record tool versions and the first failing command if blocked.
- [x] Run `just test-compatibility`. Confirm build/bin/replay.exe exists. Record the counts for Sum and Affine separately.
- [x] Check `git status --short` again. Keep generated files under ignored paths. Do not change global settings or install system software without authorization.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Reviewed the tracker, repository rules, applicable skills, and setup files. D01 has no prerequisite records. Confirmed the local Windows checkout and a clean worktree before moving this record. Located Visual Studio 2022 Community's developer shell.
- 2026-12-14: Confirmed Windows build `10.0.26300.10251` and Visual Studio 2022 Developer PowerShell `17.14.45`, with x64 host and target and MSVC tools `14.44.35207`. The checkout was at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda`. Git status in the developer shell showed only the D01 record move.
- `just doctor` was the first failing recipe (exit 1). It reported PowerShell `7.7.1`, no dependency stamp, and Git, just, Xmake, rustfmt and the compiler on PATH. It resolved `python` to the Microsoft Store shortcut, which reported `Python was not found`. The recipe stopped with `Install Python 3.11 or later with venv and pip.` No working Python version or other tool versions were verified.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

The initial Python blocker was addressed by the user-authorized uv change. In the follow-up, `just doctor` and `just setup` exited 0 with uv 0.13.9 and CPython 3.12.16 in `.tools/dev`.

The second blocker was Xmake selecting `msys (x64)` and failing to find `wasmtime.h`. The user authorized following Mirrorborn's explicit Windows x64/MSVC configuration. With that change, Xmake found Visual Studio 2022 and built the runner from the editor terminal. No global settings were changed.

D02 and D03 both depend only on D01. Run them in separate sessions, one at a time, because both can touch the recipes. D04 starts the game-specific work. D07 can start after D03 even if the game build is blocked.

## Completion

Both checks exit 0. Sum matches 324 inputs and Affine matches 2,002. A cloud or CI result cannot replace this machine's result.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.

Completed 2026-12-14 on Windows at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus the uncommitted uv and Windows toolchain changes. `just doctor`, `just setup`, `just check` and `just test-compatibility` exited 0 from the editor terminal. The x64 Visual Studio developer shell also passed `just check` and `just test-compatibility` after the fix.

- Native comparisons: Sum 324; Affine 2,002. Confirmed `build/bin/replay.exe` exists and is ignored.
- Tool versions: Git 2.56.1.windows.1, just 1.59.0, Xmake 3.1.3, rustfmt 1.11.0-stable, PowerShell 7.7.1, uv 0.13.9, CPython 3.12.16 and MSVC tools 14.44.35207.
- Reviewed the diff and status. Git whitespace checks passed. No mod staged or deployed. These checks cover only standalone execution; Linux, CI and game VM verification were not run.
