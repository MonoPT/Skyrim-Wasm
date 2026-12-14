# D09 · Observe three calls before changing dispatch

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D05 and D08. Recheck the D08 DLL hash with no hook active. Needs an approved way to invoke Papyrus in the isolated session.

**Outcome** — Record the actual return values and execution counts of the unchanged fixtures.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/phase-e/README.md (First in-game baseline), docs/research/phase-e/PhaseECaller.psc, docs/research/phase-e/PhaseEControl.psc

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Verify the effective Probe, PhaseECaller and PhaseEControl PEX hashes match D05. These scripts do not invoke themselves. If no approved caller exists, stop and ask how the user wants to trigger the fixtures.
- [ ] Use the same caller and isolated profile for each invocation. Record Baseline(), Control() and Nested(16) in that order. Repeat the sequence twice.
- [ ] Capture the return value, errors, number of completions and available frame evidence. Separate missing observations from zero counts. Do not infer observed values from instruction inspection.
- [ ] Compare with 8, 8 and 42. Stop on any difference. Keep game data and raw logs local. Do not modify the VM or scripts to make a test pass.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Complete the I0 disposable save, reload and return-to-menu checks before D10. Record the results in i0-runtime. R22 still requires the separate full input manifest and a genuine trace.

## Completion

Both passes report the expected values, one completion per call and no unexpected errors. Record the effective hashes and invocation method.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
