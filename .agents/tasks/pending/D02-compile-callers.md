# D02 · Add the Phase E scripts to the local fixture build

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01 and a local Caprica executable.

**Outcome** — Extend the existing compile-papyrus recipe to produce both nested-call fixtures. Keep the existing three scripts and checks.

**Read first** — scripts/recipes.ps1 (Compile-Fixtures), docs/research/phase-e/PhaseECaller.psc, docs/research/phase-e/PhaseEControl.psc, docs/development/setup.md

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Check the current Compile-Fixtures function. Use the user's CAPRICA path. If missing, report the exact dependency and the tested version in the setup guide.
- [ ] Copy both existing Phase E sources into the recipe's fresh build directory beside Probe.psc. Compile the control before the caller. Keep the compiler flags, error handling and directory restoration.
- [ ] Update the setup guide with the five outputs. Keep developer commands in sync. Do not edit the Papyrus bodies.
- [ ] Run `just compile-papyrus` twice. Inspect the caller with `just inspect-pex "PATH"` using the actual output path. Test a missing CAPRICA in a child shell.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D05 can use the fresh output. Give D09 the directory locally, without committing it.

## Completion

Two separate builds each produce all five PEX files. The caller contains Baseline, Control and Nested. Missing Caprica fails clearly. No install or staging occurs.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
