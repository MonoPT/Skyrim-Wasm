# Fix resumable call crash on None member array argument

- Started / last updated: 2026-12-30
- Requested outcome and acceptance criteria:
  - Diagnose and fix the in-game `EXCEPTION_ACCESS_VIOLATION` at `Skyrim-Wasm.dll+09305B0` (`mov rax, [rcx]`, `rcx = 0x8`) in `DispatchResumableCall`.
  - Diagnose and fix the two property aborts in `skyrimwasm.log`:
    1. `critterspawn.shouldSpawn` (`prop_get_obj failed` on non-auto `self` property getter) and the broken CommonLibSSE-NG `GetPropertyValue` ABI / `DispatchMethodCall1` getter dispatch in `DispatchResumableCall`.
    2. `ski_activeeffectswidget.OnVersionUpdate` (`prop_set non-auto SKI_WidgetBase.Modes` -> `prop_set failed`).
  - Diagnose and fix empty MCM menus and widespread `received incompatible args` / `Mismatched types` Papyrus errors:
    - Preserve target `TypeInfo` on all object writes (`SetObjectWithType` in `DispatchResumableCall`, `InvokeNativeFunctionSync`, `G08ArraySetCallback`, `G08WriteMemberObjCallback`, `G08PropSetCallback`, `FinishResumableStack`, and `CallHook` returns).
    - Reject non-sync `CALLPARENT` when `filter != nullptr` so `DispatchMethodCall1(self, ...)` cannot recurse into overriding child methods (e.g., `MCM_ConfigBase.OnConfigManagerReady`).
    - Reject typed non-`Form` object `ARRAY_CREATE` so the VM allocates exact typed arrays (`SKI_ConfigBase[]`, `SKI_WidgetBase[]`) instead of `Form[]`.
  - Add regression tests in `tests/translator.cpp`, verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, and re-deploy to MO2.
- Established behavior to preserve:
  - Non-null member array arguments keep identical refcounted `RE::BSScript::Array` passing.
  - Auto-property reads/writes and `GlobalVariable.Value` stay on the fast synchronous path with no performance regression.
  - Offline translator calls with `filter == nullptr` preserve existing behavior.
- Relevant files and evidence:
  - `src/plugin/skse_entry.cpp` (`DispatchResumableCall`, `IsNativeCallEligible`, `IsAutoOrGlobalWritableProperty`)
  - `src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp` (`EncodeRustHost`, `EncodeRustDispatch`)
  - `tests/translator.cpp` (`TestPropertyFilterRouting`)
  - `vendor/openpapyrus/src/engine/BSScript/IVirtualMachine.h` (slot `0x21` `GetPropertyValue` async callback signature)

## Work

- [x] Record baseline and scope
- [x] Complete authorized changes
- [x] Verify outcomes and review diff (local checks + MO2 deploy done; awaiting in-game re-test)

## Decisions and handoff

- Root cause verified via disassembly of `build/bin/Skyrim-Wasm.dll` and OpenPapyrus `VirtualMachine.cpp`.
- Non-crash aborts spotted in `skyrimwasm.log` (`critterspawn.shouldSpawn` `prop_get_obj failed`, `SKI_WidgetBase.Modes` `prop_set non-auto`) reported to the user without modification.
- Next action: user re-tests in Skyrim; move to `completed/` and commit once confirmed.

## Completion

- `just fmt`: passed.
- `just check`: passed (clang-tidy, Rust unit/integration/opcode-conformance tests, C++ tests including new `TestPropertyFilterRouting`, 53 Python tests).
- `just dist`: passed (`dist/SKSE/Plugins/Skyrim-Wasm.dll` rebuilt cleanly).
- `build/bin/skse-loader-test.exe dist/SKSE/Plugins/Skyrim-Wasm.dll`: passed (`SKSE loader checks passed`).
- `just deploy`: deployed to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.
- Limitation: in-game verification in Skyrim SE 1.6.1170 pending user launch.
