# D05 · Verify the compiled caller and its negative control

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D02. No game needed.

**Outcome** — Fail the fixture check if the caller or control no longer tests the intended target.

**Read first** — tools/verify_fixtures.py, tools/pex_info.py, tests/test_lab.py, docs/research/phase-e/prepare.py

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Inspect both compiled PEX files. Reuse the current inspector. Compare the Phase E expected instruction sequence without importing a script that executes at import time.
- [ ] Verify each Original is global, takes zero arguments and returns 7. Check the Baseline and Control calls resolve to different declaring types, store the result, add one and return it. Verify Nested calls Probe.Affine with the supplied argument.
- [ ] Add tests that alter a decoded copy to use the wrong owner and to omit the increment. Preserve the checked-in fixtures. Keep the default suite independent of Caprica.
- [ ] Run `just compile-papyrus` and `just check`. Record the three effective PEX hashes for later comparison.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D09 needs the fixture identities. D10 needs the exact target and control identities.

## Completion

The genuine files pass. Each changed copy fails for the intended reason. A successful decode alone is not an in-game result.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
