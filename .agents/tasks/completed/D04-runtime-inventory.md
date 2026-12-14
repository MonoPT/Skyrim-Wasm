# D04 · Identify one installed Skyrim and SKSE pair

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01 and read access to a user-designated local game installation.

**Outcome** — Identify the actual target before choosing a build configuration. Update this record only.

**Read first** — docs/research/upstream/README.md (First build candidate), docs/research/phase-e/README.md (G01 and G11), .agents/tasks/blocked/i0-runtime.md

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Use the configured game path or ask which installation to inspect. Do not search unrelated personal directories. Read the executable file version using PowerShell Get-Item and VersionInfo.
- [x] Identify the storefront, installed SKSE runtime DLL, loader version and matching Address Library from the selected profile or existing logs. Distinguish files on disk from the effective profile.
- [x] Check the mapping against the corresponding SKSE release header and available OpenPapyrus runtime declarations. Do not infer compatibility from an edition name.
- [x] Record versions, evidence and unresolved conflicts. Keep local paths and raw logs private. Do not launch, update, downgrade or deploy anything.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed D01 is complete with local Windows evidence. Current HEAD is `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda`; existing worktree changes are unrelated and were preserved.
- Reviewed the pinned first-build candidate, Phase E G01/G11, and the I0 runtime blocker. The documented pairings are source evidence, not evidence of a local installation. No configured game path was found in the repository or editor session. No unrelated directories, game files, profiles, or logs were searched.

## Decisions and handoff

Resumed 2026-12-14 after the user designated the Steam installation for read-only inspection. No MO2 profile was designated. Local paths and raw log lines are not recorded here.

| Component | Evidence |
| --- | --- |
| Storefront | Steam app manifest `489830` names the designated `Skyrim Special Edition` install. |
| Game | PowerShell `Get-Item` / `VersionInfo`: `SkyrimSE.exe` file and product version `1.6.1170.0`. |
| SKSE | `skse64_1_6_1170.dll` and `skse64_loader.exe` both have file version `0, 2, 2, 6`. The existing standard Skyrim SE SKSE log records initialization with SKSE `2.2.6` and packed game version `0x01064920`. That log does not identify an effective MO2 profile or demonstrate a clean launch. |
| Address Library | On-disk `Data/SKSE/Plugins/versionlib-1-6-1170-0.bin` is present; its header reports format 2 and version `1.6.1170.0`. Other version files are present, including a suffixed `versionlib-1-6-1170-0-1.bin`; they do not have the filename selected by the pinned loader for this version. No profile override or in-process load was verified. |

- The [SKSE 2.2.6 release header](https://github.com/ianpatt/skse64/blob/9398d04592a7eb9d754f2997701116df1022f1b4/skse64_common/skse_version.h) maps the Steam target to `1.6.1170` / `0x01064920`, distinct from the GOG constant.
- Pinned OpenPapyrus [`hooks.h`](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/hook/hooks.h) has a separate constructor branch for AE below `1.7.0.0`. Pinned CommonLibSSE-NG [`Module.h`](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/include/REL/Module.h) maps `1.6.x` to AE and [`IDDB.h`](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/include/REL/IDDB.h) selects the versioned `versionlib` filename for AE. These declarations do not establish that the hooks work on this installation.

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D06 target: Steam `1.6.1170.0` with SKSE `2.2.6`; use the AE/pre-1.7 classification when checking the upstream build. Keep G01 blocked until a real launch succeeds. Confirm the effective files once an isolated profile is selected.

## Completion

One installed pair and its evidence are recorded, or the task is blocked with the exact missing or conflicting component. An untested pair is not described as working.

Completed 2026-12-14 at repository `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus existing local changes. Read-only file metadata, Address Library header, historical SKSE initialization evidence, and pinned source checks agreed on the installed pair. Git whitespace checks passed. Only this record was updated. No game launch, build, update, downgrade, staging, deployment, or MO2 changes. Effective profile and OpenPapyrus runtime compatibility remain unverified.
