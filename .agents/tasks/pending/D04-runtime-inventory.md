# D04 · Identify one installed Skyrim and SKSE pair

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D01 and read access to a user-designated local game installation.

**Outcome** — Identify the actual target before choosing a build configuration. Update this record only.

**Read first** — docs/research/upstream/README.md (First build candidate), docs/research/phase-e/README.md (G01 and G11), .agents/tasks/blocked/i0-runtime.md

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Use the configured game path or ask which installation to inspect. Do not search unrelated personal directories. Read the executable file version using PowerShell Get-Item and VersionInfo.
- [ ] Identify the storefront, installed SKSE runtime DLL, loader version and matching Address Library from the selected profile or existing logs. Distinguish files on disk from the effective profile.
- [ ] Check the mapping against the corresponding SKSE release header and available OpenPapyrus runtime declarations. Do not infer compatibility from an edition name.
- [ ] Record versions, evidence and unresolved conflicts. Keep local paths and raw logs private. Do not launch, update, downgrade or deploy anything.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D06 needs the selected target. Keep G01 blocked until a real launch succeeds.

## Completion

One installed pair and its evidence are recorded, or the task is blocked with the exact missing or conflicting component. An untested pair is not described as working.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
