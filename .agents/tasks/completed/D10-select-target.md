# D10 · Implement a narrow selector for the baseline function

Created 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — Authorization for an observation-only Skyrim-Wasm hook.

**Baseline (2026-12-15)** — The user selected [OpenPapyrus AE 1.1.0](../../../docs/research/upstream/README.md#openpapyrus-110) and accepts the mod as working. Skip standalone I0, D08 and D09 reruns. The earlier DLL hash and offsets apply only to 1.0.2.0.

**Outcome** — Identify one nested target without yet changing any return value.

**Read first** — [Integration plan](../../../docs/proposals/integration.md), docs/research/upstream/README.md (First experiment after a clean launch), upstream src/engine/README.md and src/engine/BSScript/Internal/ScriptFunction.cpp

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Work in Skyrim-Wasm only. Record the original AE 1.1.0 DLL SHA-256 and verify the loaded DLL matches it. Check initialization order, VM layout assumptions, hook target and calling convention against matching 1.1.0 symbols. Test absent and mismatched modules. Report failures and install no hook in either case. Never rebuild or replace OpenPapyrus.
- [x] Inspect the actual metadata available in ScriptFunction::Call. Isolate a predicate requiring the verified original DLL and enabled test hook, a valid nested tasklet call, PhaseECaller, empty state, Original, global, zero arguments and Int result. Confirm the selected fixture identity. If information is unavailable, stop rather than broadening the match.
- [x] Test the predicate with the target, PhaseEControl.Original, wrong state, wrong signature, a top-level call and a disabled hook. Keep the existing dispatch path intact for every case.
- [x] Build only Skyrim-Wasm with Xmake. Forward all calls to the original exactly once. Use a debugger or an approved test-only diagnostic to confirm selection without modifying return slots. Observe Baseline, Control and Nested(16) through the hook. Record the Skyrim-Wasm revision, original DLL hash and hook verification evidence.
- [x] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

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

## Local AE 1.1.0 verification and Windows build (2026-12-15)

- `third-party/Open Papyrus AE/SKSE/Plugins/OpenPapyrus.dll` SHA-256: `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`
- `third-party/Open Papyrus AE/SKSE/Plugins/OpenPapyrus.pdb` SHA-256: `14fdb820634b82247ed7be22a047dc99ecebea352bdd29736a96b0372f3e79ca`
- Verified against PDB & PE: `Engine::BSScript::Internal::ScriptFunction::Call` at RVA `0x63b90` (73 bytes), dispatched via `ScriptFunction` vtable slot 15 (`+0x78`, RVA `0x113110`) from `AttemptFunctionCall`.
- Implemented `src/plugin/openpapyrus_abi.h` and updated `src/plugin/skse_entry.cpp` to verify the loaded `OpenPapyrus.dll` SHA-256 via CNG (`bcrypt.dll`) and vtable slot before installing the observation-only vtable hook.
- Updated `tests/selection.cpp` (compile-time coverage of `ExtractCallMetadata` + `SelectBaselineCall` across target, `PhaseEControl.Original`, wrong state, wrong signature, top-level call, disabled hook, and unverified module) and `tests/skse_loader.cpp` (absent and mismatched `OpenPapyrus.dll` checks).
- Completed 2026-12-15 (base commit `0529c5ccc1872cb61ed60c7b0918dbe9f1f7f2bc` + D10 changes).
- Updated `src/plugin/selection.h` (`SelectBaselineCall`) to compare `script` and `function` ASCII case-insensitively because Skyrim's `BSFixedString` interns identifiers case-insensitively (`phaseECaller` was observed at runtime). Added case-insensitivity compile-time tests in `tests/selection.cpp`.
- Built `dist/SKSE/Plugins/Skyrim-Wasm.dll` (SHA-256 `993f610385b04eb7bacad4adbd5f8cf3afaf71a46010da1912ae309ba8e88e3e`), passed `just fmt`, `just check` (`selection-tests/selector`, `replay/smoke`, 17 Python tests), and `skse-loader-test.exe`.
- In-game verification in Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0 (`OpenPapyrus.dll` SHA-256 `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
  - `skyrimwasm.log` recorded `D10 observation hook installed for OpenPapyrus AE 1.1.0.` and four `D10 observed PhaseECaller.Original (stackID=..., frames=5, thread=..., result=1)` entries (two two-pass sequences: stackIDs `96` and `2326`, `result=1` = `kSetupForVM`).
  - `Papyrus.0.log` recorded `Baseline()` = `8`, `Control()` = `8`, and `Nested(16)` = `42` on every pass. `PhaseEControl.Original` and `Nested` were not selected.
- Remaining limits: observation-only; no return value modification yet (next: D11, awaiting explicit user authorization).
