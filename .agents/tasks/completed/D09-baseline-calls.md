# D09 · Observe three calls before changing dispatch

Created and started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D05 and D08. Recheck the D08 DLL hash with no hook active. Needs an approved way to invoke Papyrus in the isolated session.

**Outcome** — Record the actual return values and execution counts of the unchanged fixtures.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/phase-e/README.md (First in-game baseline), docs/research/phase-e/PhaseECaller.psc, docs/research/phase-e/PhaseEControl.psc

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Verify the effective Probe, PhaseECaller and PhaseEControl PEX hashes match D05. These scripts do not invoke themselves. If no approved caller exists, stop and ask how the user wants to trigger the fixtures.
- [ ] Use the same caller and isolated profile for each invocation. Record Baseline(), Control() and Nested(16) in that order. Repeat the sequence twice.
- [ ] Capture the return value, errors, number of completions and available frame evidence. Separate missing observations from zero counts. Do not infer observed values from instruction inspection.
- [ ] Compare with 8, 8 and 42. Stop on any difference. Keep game data and raw logs local. Do not modify the VM or scripts to make a test pass.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress and blocker

- 2026-12-14: Reviewed the repository rules, integration plan, Phase E baseline, fixture sources, [D05](../completed/D05-verify-callers.md) and [D08](../completed/D08-clean-launch.md). D05 records the three expected PEX hashes but did not install or run the files. D08 verified unmodified OpenPapyrus startup but did not execute these calls.
- Blocked: no approved in-game caller is recorded. The fixture functions are global and have no event that runs them automatically. No game launch, installation, or runtime result. The effective PEX hashes and fresh DLL hash remain to be checked before invoking anything.
- 2026-12-14 user decision: approved writing the quest caller and verifying it compiles locally. No quest plugin, packaging, or MO2 installation authorized. Added [PhaseEBaselineQuest.psc](../../../docs/research/phase-e/PhaseEBaselineQuest.psc) with a manual `RunBaseline` entry point, two ordered passes, and `BEGIN`, `RETURN`, and `MISMATCH` trace lines. It stops on the first unexpected return. These traces would show returns observed by the caller, not internal frame or completion evidence.
- Blocked on compile verification: `CAPRICA` is not set, Caprica is not on PATH, and no `Caprica.exe`, `Quest.psc`, or `Debug.psc` was found under local `build/` or `.tools/`. No compile or game run attempted. Next: obtain the Caprica executable path and the Skyrim/Creation Kit script import directory, compile into ignored `build/`, and review the output. Do not copy game sources into the repository or create a quest plugin.

- 2026-12-14: The user supplied the compiler and game locations. Confirmed Caprica 0.3.0 SHA-256 `389fef19a803c36342fa7f733c96b6e27ef10fcd0b171af10427e29cbe153ec6`. Found `Quest.psc`, `Debug.psc`, and `TESV_Papyrus_Flags.flg` in the game's `Scripts.zip`. Extracted compile inputs only into ignored `build/d09-baseline`. From that directory, Caprica with `-g skyrim -i Source/Scripts -f Source/Scripts/TESV_Papyrus_Flags.flg --enable-debug-info=0 PhaseEBaselineQuest.psc` indexed 28,606 files and reached the caller before the 30-second tool timeout. No successful compile was observed. No game files or MO2 changed.
- 2026-12-14 user decision: rerun the same compile with a five-minute timeout. Caprica exited successfully and produced `build/d09-baseline/PhaseEBaselineQuest.pex` (SHA-256 `b3bf184a0c75a1e6ec9bafdc8e4658afb8bb3d986a80239c30faaa7b1bca5731`). `just inspect-pex` confirmed the `Quest` parent, `RunBaseline` entry point, ordered fixture calls and trace calls. Git confirmed the output is ignored; `git diff --check` passed. No source changes during the retry, no quest plugin, no install and no game run.
- D09 is still blocked on an approved test quest with the caller attached in the disposable profile. Next: decide who will provide the quest, verify the effective PEX and OpenPapyrus DLL hashes before invocation, and gather both passes. Do not create a plugin or install anything without separate approval.

- 2026-12-14: The user requested attaching the caller to a quest and deploying it. This conflicts with D09's no-staging/no-MO2-write scope and the repository's deployment restriction until a real plugin exists. No quest record, staging, deployment, or game changes made. Open question: Can the user provide an already deployed, approved test quest with the caller attached so D09 can proceed using read-only verification and a user-run session?

- 2026-12-14: The user explicitly overrode the deployment restriction for D09 and asked to attach the caller to a Dawnguard quest in the disposable profile. This does not authorize replacing the original DLC master or changing other profiles. Creation Kit, xEdit, and the Dawnguard master are present. No writes made. The user supplied the exact target Editor ID, `DLC1VQ01MiscObjective`. Read-only inspection found that the local MO2 instance lists and selects only `Default`, not the designated disposable profile. Blocked on identifying the correct MO2 instance/profile directory before creating or deploying an override. Do not deploy to `Default` or write to the shared game directory.

- User changed delivery to a local ZIP for manual Vortex installation; no direct deployment. Verified the three D05 PEX hashes against an existing build and rechecked the caller hash. Still need the winning `DLC1VQ01MiscObjective` record from the disposable Vortex load order so the test plugin can add the caller without reverting any existing quest edits. No plugin or ZIP produced yet.

- User supplied xEdit evidence that USSEP wins `DLC1VQ01MiscObjective` (`0200D06C`). Created ignored `build/d09-baseline/PhaseEBaseline.zip` for manual Vortex installation. The local override carries forward the USSEP 4.3.8a quest record and adds one property-free `PhaseEBaselineQuest` script in VMAD. No original plugin was modified. Checked the generated record structure, ZIP integrity and the four PEX payloads. Independent xEdit and game verification remain open. Next: user installs in disposable profile only, verifies the override wins in xEdit, then runs `cqf DLC1VQ01MiscObjective RunBaseline` once and supplies fresh Papyrus logs. No game or mod-manager writes by the agent.

- The user authorized enabling `bEnableLogging` and `bEnableTrace`; verified both are `1` in the Documents INI, with other bytes unchanged. The user then reported `script command cqf not found`. The proposed console trigger is unavailable in this session. This does not establish whether the quest attachment loaded; no caller result was observed. Do not change the quest, scripts, or ZIP without approval of a different trigger.

- User approved fixing the test mod after `cqf` failed. Added `OnInit` to the caller and compiled with pinned Caprica. The first invocation from the repository root failed because Caprica treated the source path as a namespace; compiling from the ignored source directory succeeded. `just inspect-pex` confirmed `OnInit` calls `RunBaseline`. Created `build/d09-baseline/PhaseEBaselineManual.zip` with one new manually started quest, `PhaseEBaselineManualQuest`, and no Dawnguard or USSEP override. Reused the three verified fixture PEX files. ZIP integrity and Git whitespace checks passed. User must disable the old package, verify the new plugin in xEdit, then try `startquest PhaseEBaselineManualQuest` in a disposable session. Runtime trigger and both result passes remain unverified. Nothing installed by the agent.

- Fresh Papyrus log from 2026-12-14 records three full two-pass sequences, beginning at 22:06:26, 22:06:49 and 22:06:54. All six passes show `8, 8, 42` in order with one matching caller return per begin and no Phase E mismatch or named script error. The log shows a VM revert and a reported save load between sequences, but not which actions triggered each sequence, internal frame/completion counts, or the full I0 save/reload/menu checklist. Rehashed deployed loose scripts: all three fixtures match D05, the caller matches the manual-start build (`91c56b77a8bcb6855379f5ef75daa5b67203ad45e74dad7012e39af3038ec10c`), and the on-disk DLL matches D06. Ask which commands or load transitions triggered the three sequences before attributing them to one manual invocation. No raw logs or paths retained in Git.

- 2026-12-14: The user confirmed entering `startquest` twice, with the second entry accidental. The log still contains three complete sequences; the two command entries do not establish which event triggered each sequence. All six passes matched at the caller boundary; internal completions and frames remain unobserved. D09 stays blocked on explaining the extra sequence. Next: confirm whether the save load was a manual reload between the two entries. No harness or game changes; do not start D10.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Complete the I0 disposable save, reload and return-to-menu checks before D10. Record the results in i0-runtime. R22 still requires the separate full input manifest and a genuine trace.

## Completion

Both passes report the expected values, one completion per call and no unexpected errors. Record the effective hashes and invocation method.

Completed 2026-12-14 by explicit user decision: the user may have entered the command more than twice and accepts the caller-observed baseline as successful without attributing each sequence to a specific command. The log shows six ordered passes returning `8, 8, 42`, with one caller-observed return per begin and no fixture errors. The deployed file hashes are recorded above. VM-internal completions and frames were not observed; this acceptance does not verify them. No harness changes or new runtime checks. Effective Address Library and the disposable save, reload, and return-to-menu checks remain open under I0. Do not start D10.
