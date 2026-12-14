# D05 · Verify the compiled caller and its negative control

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D02. No game needed.

**Outcome** — Fail the fixture check if the caller or control no longer tests the intended target.

**Read first** — tools/verify_fixtures.py, tools/pex_info.py, tests/test_lab.py, docs/research/phase-e/prepare.py

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Inspect both compiled PEX files. Reuse the current inspector. Compare the Phase E expected instruction sequence without importing a script that executes at import time.
- [x] Verify each Original is global, takes zero arguments and returns 7. Check the Baseline and Control calls resolve to different declaring types, store the result, add one and return it. Verify Nested calls Probe.Affine with the supplied argument.
- [x] Add tests that alter a decoded copy to use the wrong owner and to omit the increment. Preserve the checked-in fixtures. Keep the default suite independent of Caprica.
- [x] Run `just compile-papyrus` and `just check`. Record the three effective PEX hashes for later comparison.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed D02 evidence and decoded both Phase E PEX files from its second Windows build. The local Caprica executable still matches the pinned 0.3.0 checksum. Reviewed the existing inspector, tests and Phase E expected sequence at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus existing local changes. Do not import `prepare.py`; it reads files and writes outputs at import time.
- Added the exact Phase E signature and instruction checks to the existing fixture verifier. Tests use reduced decoded snapshots and cover wrong control owner, missing increment, wrong nested argument and a non-global control callee. Updated the setup guide; the README and justfile command descriptions remain accurate.
- Fresh Caprica build and default checks passed. The verifier accepted the genuine files and rejected two separate deep copies after changing the control owner or removing the baseline increment. The errors named the expected control target and the missing increment respectively. Rechecked the unaffected originals.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D09: SHA-256 of the specific fresh Windows Caprica 0.3.0 outputs checked here. These are local build outputs, not evidence of effective game files. Compare actual file hashes again when selecting them for D09.

| PEX | SHA-256 |
| --- | --- |
| `Probe.pex` | `55c6710f6abe52cd10f24e0224627bd12ce9b09a6decef0b91f14274bdfd7970` |
| `PhaseECaller.pex` | `c2236416ca491fcafae0c1eeda15344d84053a56ccb128fa05ce60db8fa16d9b` |
| `PhaseEControl.pex` | `e5ac11ec7240c948f24910b44cdb6c8a01827dd65e40a2fb21059af1acad01fb` |

D10: the verified target is `PhaseECaller.Original()` and the negative control is `PhaseEControl.Original()`. Both are scripted global `Int` functions in the default state with no parameters, returning 7. `PhaseECaller.Baseline()` calls the first; `PhaseECaller.Control()` calls the second. `PhaseECaller.Nested(Int value)` passes `value` to `Probe.Affine`.

## Completion

The genuine files pass. Each changed copy fails for the intended reason. A successful decode alone is not an in-game result.

Completed 2026-12-14 on Windows at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus local worktree changes. `just fmt`, `just compile-papyrus` with Caprica 0.3.0, `just check` with `CAPRICA` unset (12 tests), and Git whitespace checks passed. Reviewed the diff; source fixtures are unchanged and compiled outputs stay under ignored `build/`. No files were staged, installed or run in Skyrim. Linux/Wine and the in-game behavior remain unverified.
