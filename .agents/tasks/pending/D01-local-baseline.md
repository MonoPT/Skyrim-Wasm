# D01 · Verify the Windows checkout

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — None. Start here.

**Outcome** — Establish what already works on this machine. Only update this record.

**Read first** — README.md, docs/development/setup.md, xmake.lua

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Confirm you are in the local Skyrim-Wasm checkout on the user's Windows machine. In an x64 Visual Studio developer shell, run `git status --short` and `git rev-parse HEAD`. Preserve existing changes.
- [ ] Run `just doctor`, `just setup` and `just check` at the repository root. Setup writes verified dependencies under .tools. Record tool versions and the first failing command if blocked.
- [ ] Run `just test-compatibility`. Confirm build/bin/replay.exe exists. Record the counts for Sum and Affine separately.
- [ ] Check `git status --short` again. Keep generated files under ignored paths. Do not change global settings or install system software without authorization.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D02 and D03 both depend only on D01. Run them in separate sessions, one at a time, because both can touch the recipes. D04 starts the game-specific work. D07 can start after D03 even if the game build is blocked.

## Completion

Both checks exit 0. Sum matches 324 inputs and Affine matches 2,002. A cloud or CI result cannot replace this machine's result.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
