# Task: Fix remaining 2 skips and 15 runtime errors (1,512 plugins)

- Status: completed
- Started: 2026-12-18
- Completed: 2026-12-18
- Goal: Resolve the remaining 2 skips (`GlobalVariable.mod`, `tton_undress.GetApproach`) and top runtime errors (`5x .value VM DispatchCall failed`, `vampireclawsplayerref.OnPlayerLoadGame` sync member `PROPGET`, plus `array_create` diagnostics).

## Result

Verified in-game on the 1,512-plugin modlist (`skyrimwasm.log`, `3,241` lines, **no crash**):

- **454** functions translated and cached (`114` sync + `340` resumable).
- **0 skips** (**100.0%** translation rate across 1,512 plugins; down from `8` -> `2` -> `0`).
- **0** `read_member_i32 failed`, **0** `prop_get_i32 failed`/unresolved, **0** `.value VM DispatchCall failed`, **0** Wasmtime validation errors.
- Remaining runtime errors: `14` total (`7x call_native_method failed`, `3x VM DispatchCall failed` on `fwwidgetcontroller.updateConfig` / `nwsKar_Monitor.CheckFollower` / `MM_IntimacyScript.EnsureOStimEventRegistered`, `1x` each `array_create` (`elem_raw_type=1 length=10 ok=0`), `array_set_str`, `call_native_method_str`, `prop_set`).
- **Offline verification:** `just fmt` and `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests).
- **Deploy:** `just dist` and `just deploy` succeeded to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.

## Changes made

- `src/runtime/pex_translator.cpp`:
  - Allowed returning string literals (`ArgKind::kString`) in `emit_return_value` (fixing `tton_undress.GetApproach`).
  - Disabled `is_member_receiver` in sync `emit_prop_get` so member-object `PROPGET` routes through resumable `PROPGET` (`rk == 5`, fixing `vampireclawsplayerref.OnPlayerLoadGame`).
- `src/plugin/skse_entry.cpp`:
  - Allowed `GlobalVariable.value` in `native_filter` (`is_prop_set`, using `_stricmp`).
  - Handled `RE::TESGlobal::value` directly in `G08PropSetCallback` and `DispatchResumableCall` (fixing `GlobalVariable.mod`, `dlc2bookdungeoncontrollerscript.GetBook`, and the `5x .value VM DispatchCall failed` aborts).
  - Added `WriteLog` diagnostic in `G08ArrayCreateCallback` (`elem_raw_type`, `length`, `ok`).
