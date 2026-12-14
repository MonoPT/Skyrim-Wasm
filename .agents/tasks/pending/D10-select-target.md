# D10 · Implement a narrow selector for the baseline function

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D09, completed I0 checks and authorization for an observation-only Skyrim-Wasm hook.

**Outcome** — Identify one nested target without yet changing any return value.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/upstream/README.md (First experiment after a clean launch), upstream src/engine/README.md and src/engine/BSScript/Internal/ScriptFunction.cpp

## Work

- [ ] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Work in Skyrim-Wasm only. Verify the loaded original DLL hash, initialization order, target and calling convention against D06 and its matching PDB. Test absent and mismatched modules. Report failures and install no hook in either case. Never rebuild or replace OpenPapyrus.
- [ ] Inspect the actual metadata available in ScriptFunction::Call. Isolate a predicate requiring the verified original DLL and enabled test hook, a valid nested tasklet call, PhaseECaller, empty state, Original, global, zero arguments and Int result. Confirm the selected fixture identity. If information is unavailable, stop rather than broadening the match.
- [ ] Test the predicate with the target, PhaseEControl.Original, wrong state, wrong signature, a top-level call and a disabled hook. Keep the existing dispatch path intact for every case.
- [ ] Build only Skyrim-Wasm with Xmake. Forward all calls to the original exactly once. Use a debugger or an approved test-only diagnostic to confirm selection without modifying return slots. Repeat D09. Record the Skyrim-Wasm revision, original DLL hash and hook verification evidence.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D11 receives the tested predicate, diagnostic method and build identity.

## Completion

Only the intended nested call matches. All three observed values remain 8, 8 and 42. No frame or return behavior changes.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.
