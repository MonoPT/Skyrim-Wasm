# Task: Resolve the remaining 19 G08/S6 skips

- Status: completed
- Started: 2026-12-18
- Completed: 2026-12-18
- Goal: Resolve all 19 remaining skipped Papyrus functions reported in `skyrimwasm.log`.

## Result

All 19 remaining skips (and the `dtaMainAliasScript.Setup` runtime abort) are resolved.

- **Latest in-game `skyrimwasm.log` (265 lines):**
  - `48` translated and cached (`11` sync + `37` resumable)
  - `0` skips (down from `19` -> `7` -> `5` -> `0`)
  - `0` Wasmtime validation errors, `0` traps, `0` aborts, `0` unresolved `prop_get_i32`
- **Offline verification:** `just fmt` and `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests).
- **Deploy:** `just dist` and `just deploy` succeeded to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.

## Changes made

- `src/runtime/guest_call.h` & `src/runtime/guest_call.cpp`:
  - Added case-insensitive `host_str_eq` and registered `"env.host_str_eq"`.
  - Added `HostCallbacks::write_member_arr`, `hostWriteMemberArrCallback`, and `"env.host_write_member_arr"`.
- `src/runtime/pex_translator.cpp`:
  - Passed `fn_view` / `&fn` to missing `GetOperandType` calls and `(*type, require_import)` to `EmitRead` calls for member operands (fixing the `kCmpLt/Lte/Gt/Gte`, `kCast`, and object `kCast` stack mismatches).
  - Enabled `Opcode::kCallParent` and `Opcode::kPropGet` in CFG `is_leader` and resumable call dispatch (`receiver_kind` `4`/`5`/`6` for `PROPGET`).
  - Routed member-receiver `PROPGET` through resumable `PROPGET` in `resumable_mode` (fixing `dtaMainAliasScript.Setup`).
  - Added `mem(0)` (`self`) support in `GetMemberRawType` and `EmitRead`.
  - Handled `ArgKind::kString`, `kRawTypeString`, and `kRawTypeNone` in string `kCast`.
  - Added `host_str_eq` string `kCmpEq` (including literals) and array `kCmpEq`.
  - Allowed writing `kRawTypeNone` (via `host_write_member_obj`), `IsArrayRawType` (via `host_write_member_arr`), and `mem(1)` `::State` string (via `host_write_member_str`) in `kAssign`.
  - Allowed passing member arrays to native/resumable calls via negative member-index handles.
  - Added opcode/bit/operand/reject-reason diagnostics to `invalid instruction operands`, `invalid CAST to string`, and `unsupported resumable call`.
- `src/plugin/skse_entry.cpp`:
  - Handled `member_index == 0` (`self`) in `G08ReadMemberObjCallback`.
  - Added `G08WriteMemberArrCallback` and wired `cb.write_member_arr`.
  - Handled `member_index == 1` (`::State`) in `G08WriteMemberStrCallback` via `RE::BSScript::Object::currentState`.
  - Added negative-handle member array lookup in `DispatchResumableCall`.
  - Handled resumable `PROPGET` (`receiver_kind` `4`/`5`/`6`) via `target->GetProperty(fn_bs)` with fallback to `Get<PropName>`.
  - Switched `G08PropGetI32Callback` diagnostics to `WriteLog`.
- `tests/translator.cpp`:
  - Updated line 632 member-operand rejection assertion to `starts_with("invalid instruction operands")`.
