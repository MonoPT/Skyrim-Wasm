# D10 · Implement a narrow selector for the baseline function

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — Authorization for an observation-only Skyrim-Wasm hook.

**Baseline (2026-12-15)** — The user selected [OpenPapyrus AE 1.1.0](../../../docs/research/upstream/README.md#openpapyrus-110) and accepts the mod as working. Skip standalone I0, D08 and D09 reruns. The earlier DLL hash and offsets apply only to 1.0.2.0.

**Outcome** — Identify one nested target without yet changing any return value.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/upstream/README.md (First experiment after a clean launch), upstream src/engine/README.md and src/engine/BSScript/Internal/ScriptFunction.cpp

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [ ] Work in Skyrim-Wasm only. Record the original AE 1.1.0 DLL SHA-256 and verify the loaded DLL matches it. Check initialization order, VM layout assumptions, hook target and calling convention against matching 1.1.0 symbols. Test absent and mismatched modules. Report failures and install no hook in either case. Never rebuild or replace OpenPapyrus.
- [ ] Inspect the actual metadata available in ScriptFunction::Call. Isolate a predicate requiring the verified original DLL and enabled test hook, a valid nested tasklet call, PhaseECaller, empty state, Original, global, zero arguments and Int result. Confirm the selected fixture identity. If information is unavailable, stop rather than broadening the match.
- [ ] Test the predicate with the target, PhaseEControl.Original, wrong state, wrong signature, a top-level call and a disabled hook. Keep the existing dispatch path intact for every case.
- [ ] Build only Skyrim-Wasm with Xmake. Forward all calls to the original exactly once. Use a debugger or an approved test-only diagnostic to confirm selection without modifying return slots. Observe Baseline, Control and Nested(16) through the hook. Record the Skyrim-Wasm revision, original DLL hash and hook verification evidence.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Decisions and handoff

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

D11 receives the tested predicate, diagnostic method and build identity.

## Completion

Only the intended nested call matches. All three observed values remain 8, 8 and 42. No frame or return behavior changes.

Record the date, revisions, checks, actual results and remaining limits here. Move this file to completed/ only after verification. Stop after this task.

## Cloud work

Started 2026-12-15 with user authorization for the plugin foundation and D10. The Windows loader registers for SKSE PostLoad and reports OpenPapyrus.dll presence through debugger output. The portable selector checks modeled call metadata, including a verified-module gate, and has compile-time coverage of the target and rejection cases. The loader awaits verified in-game metadata before it can call that selector.

Linux Xmake build and both tests passed. All 13 Python tests passed. Zig 0.15.2 produced build/windows/Skyrim-Wasm.dll and objdump confirmed SKSEPlugin_Load and SKSEPlugin_Version exports. New C++ formatting and git whitespace checks passed. Native Windows build and in-game loading remain unverified.

Blocked on the shipped OpenPapyrus AE 1.1.0 DLL and matching PDB. Neither is present in the checkout, and upstream GitHub lists no release assets. Next record the DLL SHA-256, verify its symbol identity and the actual ScriptFunction::Call ABI and metadata, then implement the observation hook and capture the three fixture calls locally.

Cloud loader build SHA-256

```text
bb12fec4f6aecaea7f5da3cc78f574a891efcd5ff7ae98ef6459a2b840bdd994
```

Follow-up 2026-12-15. The rebuilt cross-compiled loader passed export, compatibility, registration and PostLoad checks under Wine 10.0 using a mock SKSE interface. This verifies the loader path. The observation hook still requires the actual OpenPapyrus binary and matching symbols.
