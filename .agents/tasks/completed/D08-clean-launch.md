# D08 · Verify the unmodified VM in an isolated game session

Created and started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D06 shipped DLL identification and a user-authorized, already prepared disposable test installation.

**Outcome** — Confirm the exact unmodified DLL loads before introducing any experimental code.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/phase-e/README.md (G01), .agents/tasks/blocked/i0-runtime.md, upstream src/main.cpp

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Confirm the user has selected an isolated test session with the D04 runtime and original OpenPapyrus mod installed without Skyrim-Wasm. Match the shipped AE 1.0.2.0 DLL to D06. Verify the effective DLL hash. If absent, stop. Do not write to MO2, create a package or overwrite a live installation.
- [x] Use the user-run SKSE launch method. Record fresh log timestamps and identify the loaded DLL, versions and initialization evidence. A main menu alone is insufficient.
- [x] Use only a disposable session. Check startup and normal exit. Report missing dependencies, load errors or crashes before trying any changes.
- [x] Summarize the result in i0-runtime and the Phase E tracker without paths, saves or complete logs. Keep unresolved acceptance items open.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress and blocker

- 2026-12-14: Reviewed the repository instructions, integration plan, Phase E G01, I0 blocker, and prerequisite records. [D04](../completed/D04-runtime-inventory.md) identified Steam Skyrim `1.6.1170.0` and SKSE `2.2.6` through read-only inspection; no effective profile was designated. [D06](../completed/D06-upstream-build.md) identified the shipped AE `OpenPapyrus.dll` `1.0.2.0`, SHA-256 `04c5b221dee9fc7229d47db7dc1c85dc2c83accace16dc74c9e206c7e626cc16`. Neither record verifies an isolated launch.
- Blocked before inspecting game files or launching: no prepared disposable profile or installation and no approved SKSE launch method were identified, and D04 did not authorize a launch. Upstream `src/main.cpp` review and effective DLL verification remain open. No game or MO2 files changed; no new runtime evidence for I0 or Phase E.
- 2026-12-14 user decision: The user will launch Skyrim themselves and tell the agent when to read the logs. Do not launch the game or add instrumentation to the baseline. D08 remains blocked until the user confirms the disposable session and provides fresh startup and exit evidence for read-only review. Verify the effective OpenPapyrus DLL hash before closing D08.

- User supplied the profile and startup excerpt and designated the SKSE log directory for read-only inspection. On 2026-12-14, the loader log was last written at 21:09:30 and reported Skyrim `1.6.1170.0`. `skse64.log` had the same write time but was empty. The OpenPapyrus log was last written at 21:10:13; the supplied excerpt reports `1.0.2.0`, DLL initialization at 21:09:40, VM replacement and native function registration at 21:10:13. This is startup evidence, not proof of the effective DLL hash, effective Address Library, absence of Skyrim-Wasm, or normal exit. Next: obtain the effective profile DLL location or its SHA-256 and confirm isolation and normal exit. No game or profile files changed.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D09 may use the same test environment. Keep the same original mod installed for all later tests.

## Completion

Fresh evidence identifies the loaded unmodified plugin and exact target. A failed initialization, unknown DLL or missing authorization blocks the task.

Completed 2026-12-14 at Skyrim-Wasm `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local worktree changes. The user confirmed the session was disposable, Skyrim-Wasm was disabled, and the game exited normally. Read-only inspection verified file and product version `1.0.2.0` and an exact D06 SHA-256 match for the DLL the user identified as effective. The fresh loader log identifies Steam Skyrim `1.6.1170.0` and SKSE `2.2.6`. Reviewed pinned OpenPapyrus `15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2:src/main.cpp`: `SKSEPluginLoad` logs `DLL initialized` after `SKSE::Init`; the runtime excerpt also reports the replacement VM and Papyrus registration. Normal exit is user-confirmed, not logged. The effective Address Library was not independently verified. D09 calls and I0 save, reload and menu checks remain open. Tracker-only changes; no build, staging, deployment or MO2 writes.
