# D08 · Verify the unmodified VM in an isolated game session

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D06 and a user-authorized, already prepared disposable test installation.

**Outcome** — Confirm the exact unmodified DLL loads before introducing any experimental code.

**Read first** — docs/research/phase-e/README.md (G01), .agents/tasks/blocked/i0-runtime.md, upstream src/main.cpp

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Confirm the user has selected an isolated test session with the D04 runtime and D06 DLL. Verify the effective DLL hash. If absent, stop. Do not write to MO2, create a package or overwrite a live installation.
- [ ] Use the approved SKSE launch method. Record fresh log timestamps and identify the loaded DLL, versions and initialization evidence. A main menu alone is insufficient.
- [ ] Use only a disposable session. Check startup and normal exit. Report missing dependencies, load errors or crashes before trying any changes.
- [ ] Summarize the result in i0-runtime and the Phase E tracker without paths, saves or complete logs. Keep unresolved acceptance items open.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D09 may use the same test environment. Keep the verified baseline DLL available separately.

## Completion

Fresh evidence identifies the loaded unmodified plugin and exact target. A failed initialization, unknown DLL or missing authorization blocks the task.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
