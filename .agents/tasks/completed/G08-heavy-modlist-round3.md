# Fix remaining 14 runtime errors on 1,512-plugin heavy modlist

- Started: 2026-12-18 / Last updated: 2026-12-18
- Requested outcome and acceptance criteria: Fix all 14 remaining runtime errors observed in the latest 1,512-plugin heavy-modlist run (`7x call_native_method failed`, `3x VM DispatchCall failed`, `1x array_create failed`, `1x array_set_str failed`, `1x call_native_method_str failed`, `1x prop_set failed`). Pass `just fmt`, `just check`, `just dist`, and `just deploy`, then verify in-game.
- Established behavior to preserve: Zero translation skips on the 1,512-plugin modlist, zero Wasmtime validation errors, no crashes, all existing offline tests passing.
- Explicit exclusions and dependencies: In-game verification requires the user to run Skyrim with the deployed DLL.
- Relevant files and evidence:
  - `src/plugin/skse_entry.cpp`
  - `src/runtime/pex_translator.cpp`
  - `docs/compatibility/heavy-modlist-2026-12-18.md`

## Work

- [x] Record baseline and scope
- [x] Inspect exact log lines for all 14 runtime errors
- [x] Trace root causes in `skse_entry.cpp` and `pex_translator.cpp`
- [x] Implement fixes for all errors
- [x] Format, build, run `just check`, deploy
- [x] Verify in-game log with user

## Decisions and handoff

- Active work started on 2026-12-18 after user requested "do 1. fix all errors".
- Fixes applied in `src/plugin/skse_entry.cpp` and `src/runtime/pex_translator.cpp`:
  - `InvokeNativeFunctionSync`: treat `None` receivers and non-static `fn_not_found` as logged no-ops returning `0`/`None` (matching Papyrus).
  - `G08ArrayCreateCallback`: pass `"Form"` class name to `CreateArray2` when `elem_raw_type == 1` (`kObject`).
  - `G08ArraySetStrCallback`: treat `None` array or out-of-bounds index as a logged no-op returning `true`.
  - `G08PropSetCallback` + `pex_translator.cpp` (`kPropSet`): use `-1` for `self` and `0` for `None`; ignore writes to `None`; match property names case-insensitively with `HashPropNameLower`; log non-auto/missing properties.
  - `DispatchResumableCall`: try `vm->GetPropertyValue(...)` and check `autoVarIndex >= 0` directly during the parent walk for `PROPGET`, logging `getter->GetIsNative()` if `DispatchMethodCall1` fails.

## Completion

- Checks: `just fmt` + `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests); `just dist` + `just deploy` exited `0`.
- In-game verification (1,512-plugin modlist, `2026-12-18 23:26`, 2,965 log lines): `456` translated (`123` sync + `333` resumable), `0` skips, `0` Wasmtime validation errors, `0` runtime aborts, no crash.
- Outcome: Completed 2026-12-18. Two non-fatal conditions logged and handled cleanly (`prop_set ignored on None`, `native_sync missing method` for `ccBGSSSE001_BYOHBuildingObject.AddForm`).
