# D06 · Build one unchanged OpenPapyrus target locally

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D04. Use the existing i0-runtime blocker as the evidence log.

**Outcome** — Produce one clean upstream build for the selected pair or identify its first reproducible blocker. No source patches.

**Read first** — docs/research/upstream/README.md, docs/research/experiments/openpapyrus-cross-build.md, docs/research/phase-e/README.md, upstream CMakePresets.json and local-env-TEMPLATE.cmake

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Inspect an isolated OpenPapyrus checkout at 15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2 and alandtse/CommonLibSSE-NG at ea5d53a6422ac604d8dbfaf245c09775ea8a9445. Verify revisions and status before touching local settings.
- [ ] Read upstream instructions. Run `cmake --list-presets` there. The documented presets target Linux cross-builds. Do not assume a native Windows preset exists. Use only a supported local environment matching the selected runtime.
- [ ] If that path exists, configure in a fresh build directory with the actual SDK, CRT, vcpkg and CommonLib paths. Build the unchanged target. Keep upstream CMake separate from this project's Xmake.
- [ ] If the path is unsupported or clang-cl rejects -fwrapv under /WX, record the command, versions and exact error. Stop and ask the user before changing flags, creating another preset or switching build strategy.
- [ ] Record the DLL hash and verify the working tree has no tracked changes. Do not install the result.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Update i0-runtime with build evidence only. D08 still requires a user-authorized isolated launch.

## Completion

One clean DLL can be traced to source, toolchain and target, or the record is explicitly blocked. A standalone replay executable does not satisfy this task.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
