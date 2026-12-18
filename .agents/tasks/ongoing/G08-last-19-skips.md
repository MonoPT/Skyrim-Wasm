# Task: Resolve the remaining 19 G08/S6 skips

- Status: ongoing
- Started: 2026-12-18
- Goal: Resolve all 19 remaining skipped Papyrus functions reported in `skyrimwasm.log`.

## Progress

Reduced skips from **19 -> 5** with **0 Wasmtime validation errors** (verified via in-game `skyrimwasm.log`, 292 lines; offline `just fmt` and `just check` pass with 3/3 C++ tests and 17/17 Python tests):

- Fixed in `src/runtime/pex_translator.cpp`, `src/runtime/guest_call.cpp`, and `src/plugin/skse_entry.cpp`:
  - Passed `fn_view` / `&fn` to missing `GetOperandType` calls and `(*type, require_import)` to `EmitRead` calls for member operands.
  - Enabled `Opcode::kCallParent` in CFG `is_leader` and resumable call dispatch.
  - Added `mem(0)` (`self`) support in `GetMemberRawType`, `EmitRead`, and `G08ReadMemberObjCallback`.
  - Handled `ArgKind::kString`, `kRawTypeString`, and `kRawTypeNone` in string `kCast`.
  - Added case-insensitive `host_str_eq` and wired string/array `kCmpEq`.
  - Allowed writing `kRawTypeNone` to member variables via `host_write_member_obj(member_index, 0)`.
  - Allowed passing member arrays into native/resumable calls via negative member-index handles (`ResolveArrayPtr`).
  - Added diagnostic context to `invalid instruction operands` and `unsupported resumable call`.

### Now translating in WASM (formerly skipped)
`ahzmainquest.Maintenance`, `ussep_versiontrackingscript.ProcessRetroScripts`, `ussep_versiontrackingscript.AddInstalledContentText`, `SKI_ConfigMenu.OnGameReload`, `SKI_WidgetBase.IsExtending`, `ski_questbase.CheckVersion` (x4), `critterspawn.VanillaLoopBreak`, `critterspawn.GetPlayerDistance`, `Critter.CheckViableDistance`, `Critter.CheckViability`, `zzzTelekinesisTrapAliasScript.Maintenance`, `zzzTelekinesisTrapAliasScript.ModifySpell` (plus newly translated `Survival_MainScript.PromptToStartSurvivalMode`).

### Remaining 5 skips (+ 1 runtime abort)
1. `SKI_ConfigBase.OnGameReload`: `op=13` (`kAssign`), `mem(21) = loc(1)` (writing `Array` to member).
2. `SKI_WidgetBase.OnGameReload`: `op=13` (`kAssign`), `mem(8) = loc(5)` (writing `Array` to member).
3. `Form.GotoState`: `op=13` (`kAssign`), `mem(1) = loc(1)` (writing `::State`).
4. `dlc1vampireturnscript.MakeAliasesEyesRed`: `op=28` (`PROPGET AliasArray` on `loc(1)` returning `Array`).
5. `critterspawn.shouldSpawn`: `op=28` (`PROPGET parentCell`, non-auto getter rejected by `native_filter` as `not_simple`).
6. Runtime abort: `dtaMainAliasScript.Setup` (`prop_get_i32 failed`). Replace the `SKSE::log::info` calls in `G08PropGetI32Callback` with the `skyrimwasm.log` helper to see the exact `form_id`/`prop_hash`/`raw_type`.

## Next step

Implement the remaining 5 cases (array member write, `::State` write, `PROPGET` getter / `kLocal` receiver / `Array` return) and switch `G08PropGetI32Callback` logging to the `skyrimwasm.log` writer.
