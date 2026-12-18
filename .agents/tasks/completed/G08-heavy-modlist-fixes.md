# Task: Fix heavy-modlist stress-test findings (1,512 plugins)

- Status: completed
- Started: 2026-12-18
- Completed: 2026-12-18
- Goal: Fix the top issues surfaced by the 1,512-plugin run (`444` translated, `8` skips, `92x read_member_i32 failed`).

## Result

Verified in-game on the 1,512-plugin modlist (`skyrimwasm.log`, `3,029` lines, **no crash**):

- **453** functions translated and cached (`120` sync + `333` resumable), up from `444`.
- **2** skips (**99.6%** translation rate), down from `8`:
  - `GlobalVariable.mod` (`PROPSET rejected by filter`)
  - `tton_undress.GetApproach` (`invalid CFG RETURN operand`)
- **`92x read_member_i32 failed` -> `0x`.**
- Total runtime errors dropped from `110` -> `15` (`3x call_native_method failed`, `8x VM DispatchCall failed` across 6 scripts, `1x` each `prop_set`, `call_native_method_str`, `prop_get_i32`, `array_set_str`, `array_create`).
- **Offline verification:** `just fmt` and `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests).
- **Deploy:** `just dist` and `just deploy` succeeded to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.

## Changes made

- `src/runtime/pex_translator.cpp`:
  - `EmitRead` emits negative member-index handles (`-local_index`) for array member reads instead of falling through to `host_read_member_i32`.
  - `CheckTypedRead` allows `mem(0)` (`self`) for object reads and `mem(>=2)` for array reads (keeping `mem(1)` rejected).
  - `emit_non_branch_insn` handles `mem = "string literal"` writes via `host_write_member_str` for `mem(1)` and `mem(>=2)`.
- `src/plugin/skse_entry.cpp`:
  - `G08ReadMemberI32Callback` returns `0` for `raw_type == 0ULL` (`None`) and truthiness (`0`/`1`) for non-scalar members.
  - `DispatchResumableCall` resolves `PropertyInfo::getFunction` from `target->GetTypeInfo()` (walking parent classes) and returns `None` when no getter exists.
