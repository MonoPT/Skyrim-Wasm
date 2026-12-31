# Rust opcode parity, unbounded compiler FFI, and runtime performance

**Status:** Implemented (Phases 1–4 implemented and offline-verified on `rust-port`; live AE 1.6.1170 / OpenPapyrus 1.1.4.0 verification pending)
**Date:** 2026-12-30  
**Branch:** `rust-port`  
**Upstream reference:** Pinned OpenPapyrus 1.1.4 (`vendor/openpapyrus/`, based on `e191d51e2ed6d2160a7fa8cb6ce4c4cc09e1e953`) and `CommonLibSSE-OpenPapyrus` (`42b03c38a139de71b7a38f562cc416422e62ebe7`).

## 1. Context

Skyrim-Wasm now compiles and executes Papyrus exclusively through Rust (`papyrus-ir`, `papyrus-wasm`, `skyrim-ffi`, `wasm-runtime` with statically linked Wasmtime 48.0.11). C++ is limited to SKSE, CommonLibSSE-NG, OpenPapyrus hooks, and a thin FFI/packed-stream decoder bridge.

All 36 Papyrus opcode IDs (`0..=35`) are wired in Rust, and Batch 2.5 verified scalar arithmetic, loops, strings, arrays, scalar members, object receivers, and resumable calls in Skyrim AE 1.6.1170. However, four categories of work remain before Rust reaches full heavy-modlist parity and minimal per-call overhead:

1. **Opcode and operand parity** with OpenPapyrus 1.1.4 (what real 1,500-plugin modlists actually emit).
2. **Compiler FFI size caps** (`256` instructions, `256` slots, `32 KiB` Wasm output, `16 KiB` text pool).
3. **Per-call Wasmtime instantiation overhead** (`22.3 µs` store/linker setup vs `3.6 µs` execution in Run 2 G09 measurements).
4. **Standalone test/doc consolidation and later roadmap items** (`lab.py` Rust integration, `SR06` guest SDK, `SR05` Mudcrab, `G11` multi-runtime).

## 2. Phase 1 · Rust opcode and operand parity (implemented)

Every semantic rule below is verified against `vendor/openpapyrus/src/engine/BSScript/Internal/CodeTasklet.cpp`, `Util.cpp`, and `CommonLibSSE-OpenPapyrus/src/RE/V/Variable.cpp`:

### 2.1 Truthiness (`NOT` 10, `CAST -> Bool` 14, `JMPT` 21, `JMPF` 22)

OpenPapyrus delegates all four operations to `RE::BSScript::Variable::IsTruthyValue()` (`Variable.cpp:213-258`):

| Source type | OpenPapyrus rule | Wasm lowering |
| --- | --- | --- |
| `None` | `false` | `i32.const 0` |
| `Int` | `value != 0` | `i32.const 0; i32.ne` |
| `Bool` | `value != 0` | `i32.const 0; i32.ne` |
| `Float` | `fabs(value) >= 0.0001f` (`FLOAT_MINIMUM`; `NaN` is falsy) | `f32.abs; f32.const 0.0001; f32.ge` |
| `Object` | `ptr != nullptr` | `i32.const 0; i32.ne` |
| `String` | `!empty` | `i32.const 0xffff; i32.and; i32.const 0; i32.ne` |
| `Array` | `ptr != nullptr && size() > 0` (empty arrays are falsy) | `call host_array_length; i32.const 0; i32.gt_s` |

### 2.2 Full `CAST` coverage (opcode 14)

Verified against `CodeTasklet::ConvertVariable()` (`CodeTasklet.cpp:1622-1735`) and `FormatVariableValueName()` (`Util.cpp:260-340`):

- **To `Bool`:** `IsTruthyValue()` for all types (`Int`, `Float`, `Bool`, `String`, `Object`, `Array`, `None`).
- **To `Int`:** `Float` (`i32.trunc_sat_f32_s`), `Bool` (`0`/`1`), and **`String`** via built-in `host_str_to_i32` (base-10 `strtol` semantics, clamped to `i32::MIN..=i32::MAX`, `0` on non-numeric input).
- **To `Float`:** `Int` (`f32.convert_i32_s`), `Bool` (`0.0`/`1.0`), and **`String`** via built-in `host_str_to_f32` (`strtod` semantics, `0.0` on non-numeric input).
- **To `String`:**
  - `String` → no-op.
  - `None` → `"None"` (built-in `host_none_to_str` or constant string).
  - `Bool` → `"True"` / `"False"` (`Util.cpp:202-203`, built-in `host_bool_to_str`).
  - `Int` → `"%d"` (`host_i32_to_str`, already in `wasm-runtime`).
  - `Float` → `"%f"` 6-decimal format (`host_f32_to_str`, already in `wasm-runtime`).
  - `Object` → `host_obj_to_str` (`"None"` if null, else `"[TypeName <0x...>]"`, already in `wasm-runtime` and `skse_entry.cpp`).
- **To `Object`:**
  - `None` → `0` (null object handle).
  - `Object` → `host_obj_cast(handle, type_ptr, type_len)` using the target variable's resolved Papyrus class name (`fn.var_type_names` / member `ObjectTypeInfo::GetName()`), already in `wasm-runtime` and `skse_entry.cpp`.
- **To `Array`:** Rejected (matches OpenPapyrus `CodeTasklet.cpp:1714-1723`).

### 2.3 `None` literal values (`Operand::Null`)

Distinct from `Operand::Discard` (discarded call destination / void `RETURN`), `Operand::Null` represents the Papyrus `None` value literal (`ArgKind::kNone` / `Value::None`):

- `ASSIGN` (`13`): `x = None` for `Object`, `Array`, and `String` destinations (writes handle `0`).
- `CMP_EQ` (`15`): `x == None` / `None == x` for `Object` and `Array` (`CodeTasklet.cpp:950-952`: `VariableHasNoObjectPtr` → `handle == 0`).
- `RETURN` (`26`): `Return None` for `Object`, `Array`, and `String` return types (returns `0`).
- `CALLMETHOD`/`CALLPARENT`/`CALLSTATIC` (`23–25`): `None` literal arguments pass tag `None` (`3`) and raw bits `0`.
- `PROPSET` (`29`): `Prop = None` passes `ScalarKind::None` (`3`) and `0`.
- `ARRAY_SETELEMENT` (`33`), `ARRAY_FINDELEMENT` (`34`), `ARRAY_RFINDELEMENT` (`35`): `arr[i] = None` and `arr.Find(None)` on `Object[]` arrays pass handle `0` (`CodeTasklet.cpp:1440-1444`).

### 2.4 `mem(0)` (`self`), `mem(1)` (`::State`), and array `CMP_EQ`

- **`mem(0)` (`self`):** Read-only `Object` (`CodeTasklet.cpp:1780,1839`). Reading emits `host_read_member_obj(0)` (already implemented in `skse_entry.cpp:2884`). Writes are rejected by the IR.
- **`mem(1)` (`::State`):** Read/write `String` (`CodeTasklet.cpp:1783,1845`). Writes emit `host_write_member_str(1, handle)` (already in `skse_entry.cpp:2952`); reads emit `host_read_member_str(1)` (add `member_index == 1` branch to `G08ReadMemberStrCallback`).
- **Array `CMP_EQ` (`15`):**
  - `arr == None` / `None == arr`: `handle == 0` (`CodeTasklet.cpp:950-952`).
  - `arr1 == arr2`: OpenPapyrus (`CodeTasklet.cpp:54-84`) performs element-wise equality (and treats a null array as equal to an empty array). Add a `host_array_eq(h0, h1) -> i32` callback for exact parity rather than misleading pointer equality.
- **Self `PROPSET` and member call destinations:** Allow member/array/object/`None` values in self `PROPSET` (using `RustValue` instead of `RustScalarOperand`) and check `native_filter` for `GlobalVariable.value`.

## 3. Phase 2 · Unbounded slice-based compiler FFI (implemented)

Replaced the fixed-size `RustProgramV2..V6`, `RustTextV4`, `RustOutputV2`, and `RustCallPolicyV7` structs with the slice-based V8 C ABI (`RustProgramV8`, `RustStepV8`, `RustOperandV8`, `RustCompileBuffer`, `skyrim_compile_program_v8`, `skyrim_compile_buffer_free_v8`):

- Raised hard limits from `256` instructions / `256` slots / `16 KiB` text / `32 KiB` output to `16,384` instructions, `2,048` slots, `28 KiB` static text (validated jointly with the dynamic resumable frame offset below the 32 KiB string heap), and `1 MiB` Wasm output.
- Added 2-level chunked Wasm `br_table` dispatch (`128` instructions per chunk) for functions over `256` instructions so control-frame nesting stays at most `258` blocks.
- Eliminated the 122 KiB of fixed per-compile heap allocations in `pex_translator.cpp` and raised the `skse_entry.cpp` entry-count guard to `2,048`.

## 4. Phase 3 · Wasmtime `InstancePre`, pooling allocator, and standalone benchmarks (implemented)

1. Added standalone release benchmark [`crates/wasm-runtime/examples/bench_workloads.rs`](../../crates/wasm-runtime/examples/bench_workloads.rs) covering tight math, array, string, host-callback, single-call, and resumable workloads, and recorded before/after measurements in [`docs/benchmarks/standalone-wasm-runtime-2026-12-30.md`](../benchmarks/standalone-wasm-runtime-2026-12-30.md).
2. Replaced per-call `Linker::new` + import closure registration in `PreparedHost` ([host.rs](../../crates/wasm-runtime/src/host.rs), [callbacks.rs](../../crates/wasm-runtime/src/host/callbacks.rs)) with a shared `Linker<HostState>`, per-module `wasmtime::InstancePre<HostState>`, O(1) `u64` callback-presence bitmask check, and stack `[Val; 16]` argument buffer — cutting host-importing setup from `2.70–3.40 µs` to `0.90 µs` (`3.0–3.8x`).
3. Enabled Wasmtime `PoolingAllocationConfig` (`64` concurrent slots, `4 MiB` max memory, `64 KiB` resident page, `memory_init_cow(false)`, with automatic fallback to on-demand allocation) — cutting `string_concat_loop_50` from `32.40 µs` to `17.40 µs` (`1.86x`) and `resumable_2step_cycle` from `84.50 µs` to `53.60 µs` (`1.58x`).

## 5. Phase 4 · Cleanup, compatibility tooling, and CI (implemented)

- Wired `tools/lab.py` (`prepare`, `compare`, `compare_trace`, `inspect-pex`) to compile and verify `Probe.pex` through the production Rust compiler (`papyrus-pex --function <name>` + `papyrus-wasm`) alongside the Phase B reference compiler across all 2,326 cases (closes Alignment Audit #4).
- Fixed Linux cross-compilation CI in `.github/workflows/standalone.yml` (`gcc-mingw-w64-x86-64` for `windows-sys` `dlltool`/MinGW build tools) and guarded CommonLib logging in `src/plugin/skse_entry.cpp` (`G08PropGetF32Callback`) for non-CommonLib Linux cross-builds.
- Reconciled [alignment-audit.md](../development/alignment-audit.md) and moved superseded task records (`SR01-bridge.md`, `phase-e.md`) to `.agents/tasks/completed/`.
- Later queued work remains tracked separately: `SR06` guest SDK / WIT alignment (`pending/SR06-sdk.md`), `SR05` Mudcrab backend (`pending/SR05-mudcrab.md`), `G11` SE 1.5.97 / 1.7.104 runtimes (`blocked/G11-commonlib-multi-runtime.md`).
