# D02 · Add the Phase E scripts to the local fixture build

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01 and a local Caprica executable.

**Outcome** — Extend the existing compile-papyrus recipe to produce both nested-call fixtures. Keep the existing three scripts and checks.

**Read first** — scripts/recipes.ps1 (Compile-Fixtures), docs/research/phase-e/PhaseECaller.psc, docs/research/phase-e/PhaseEControl.psc, docs/development/setup.md

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Check the current Compile-Fixtures function. Use the user's CAPRICA path. If missing, report the exact dependency and the tested version in the setup guide.
- [x] Copy both existing Phase E sources into the recipe's fresh build directory beside Probe.psc. Compile the control before the caller. Keep the compiler flags, error handling and directory restoration.
- [x] Update the setup guide with the five outputs. Keep developer commands in sync. Do not edit the Papyrus bodies.
- [x] Run `just compile-papyrus` twice. Inspect the caller with `just inspect-pex "PATH"` using the actual output path. Test a missing CAPRICA in a child shell.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed D01 is complete, with 324 Sum and 2,002 Affine native comparisons. Current HEAD is `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda`; the existing uv and Windows toolchain changes are uncommitted and were preserved.
- Reviewed `Compile-Fixtures`, both Phase E sources, and the setup guide. The recipe still requires `CAPRICA` to name an existing file before it creates a fixture output directory. `CAPRICA` is not set in the editor terminal process, or at user or machine scope. Setup documents Caprica 0.3.0 as the tested version.

## Decisions and handoff

Resumed 2026-12-14. The user supplied the local Caprica folder. Its `Caprica.exe` matches the Phase E research SHA-256 for Caprica 0.3.0. With `CAPRICA` set only for the command, the original three-script recipe exited 0 and both existing checks passed. The recipe now copies both Phase E sources and compiles the control before the caller. Updated the setup guide, README and justfile help. Verified the two fresh builds and inspected the caller. D05 and D09 can use the second Windows build directory shared in the session; do not commit generated outputs or local compiler paths.

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D05 can use the fresh output. Give D09 the directory locally, without committing it.

## Completion

Two separate builds each produce all five PEX files. The caller contains Baseline, Control and Nested. Missing Caprica fails clearly. No install or staging occurs.

Completed 2026-12-14 on Windows at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local worktree changes. Two independent `just compile-papyrus` runs exited 0 with Caprica 0.3.0. Both directories contained `Probe.pex`, `ValueBase.pex`, `ValueChild.pex`, `PhaseEControl.pex` and `PhaseECaller.pex`. The existing instruction checks passed, including a direct run of the fixture verifier on both directories.

`just inspect-pex` confirmed `Baseline`, `Control` and `Nested` in the second caller. Running `just compile-papyrus` with `CAPRICA` unset in a child process exited 1 with the expected setup message. `just check` and Git whitespace checks passed. Papyrus sources are unchanged. No Skyrim install, staging, deployment or game VM test was performed. Linux/Wine was not tested.
