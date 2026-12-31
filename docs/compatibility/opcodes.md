# Skyrim 3.2 instruction coverage

31 December 2026 · [OSR decision](../architecture/decisions/0002-osr-deoptimization.md) · [Batch 2.5 Rust validation](rust-port-validation-2026-12-30.md) · [Heavy-modlist report](heavy-modlist-2026-12-18.md) · [R22–R25 findings](../research/phase-f/README.md) · [Inspector](../../tools/pex_info.py) · [Rust compiler](../../crates/papyrus-wasm/src/program.rs) · [Packed decoder bridge](../../src/runtime/pex_translator.cpp) · [Phase B compiler](../research/phase-b/compiler.py)

The inspector recognizes all 36 Skyrim opcode layouts. Skyrim-Wasm now compiles Papyrus exclusively in Rust (`crates/papyrus-wasm` via `crates/skyrim-ffi`) and executes generated modules through the Rust-owned Wasmtime 48.0.11 runtime (`crates/wasm-runtime`). The C++ bridge (`src/runtime/pex_translator.cpp`) decodes OpenPapyrus's packed instruction stream and forwards validated instructions to Rust, while `src/plugin/skse_entry.cpp` handles SKSE, CommonLibSSE-NG, and OpenPapyrus VM hooks. Each row gives the number of fixed operands. Calls also have a tagged argument count and argument values. Reading an instruction does not prove execution matches Skyrim.

The [Rust compiler](../../crates/papyrus-wasm/src/program.rs) accepts `Int`, `Float`, `Bool`, `String`, `Object`, `Array`, and `None` (`::nonevar` local / void return) slots across opcodes 0–35. Scalar arithmetic and comparisons match OpenPapyrus 1.1.4 (`CodeTasklet.cpp`): `Float` equality and ordering use `FLOAT_MINIMUM` (`0.0001f`), `FDIV` skips the store when `!(|rhs| >= 0.0001f)`, integer comparisons compare the 32-bit wrapping difference against zero, and truthiness (`NOT`, `CAST -> Bool`, `JMPT`, `JMPF`) matches `Variable::IsTruthyValue()` (`CommonLibSSE-OpenPapyrus/src/RE/V/Variable.cpp:213-258`) across `Int`, `Float` (`|v| >= 0.0001f`, so tiny floats and `NaN` are falsy), `Bool`, `String` (`len != 0`), `Object` (`handle != 0`), `Array` (`host_array_length > 0`), and `None` (`false`).

`CAST` (14) covers scalar conversions, `Int`/`Float`/`Bool`/`Object`/`String`/`None` to `String` (`Util.cpp:FormatVariableValueName`), `String` to `Int`/`Float` (`strtol`/`strtod` tolerance without error trapping), `Object` to `Object` via `host_obj_cast` (backed by `VirtualMachine::CastObject`), and any value to `Bool`. `None` literals (`Operand::Null`) work in `ASSIGN`, `CMP_EQ`, `RETURN` (void or nullable return), `CAST`, call arguments, `PROPSET`, and `Object[]` `ARRAY_{SET,FIND,RFIND}`. Reserved members `mem(0)` (`self`, read-only `Object`) and `mem(1)` (`::State`, read/write `String`) are supported alongside user members `mem(2+)`. Array `CMP_EQ` handles `arr == None` (`handle == 0`) and `arr1 == arr2` via `host_array_eq` (null equals empty; element-wise comparison). Up to 16,384 instructions, 2,048 slots, 28 KiB of static text literals (bounded jointly with the resumable frame below the 32 KiB string heap), and 1 MiB of compiled Wasm output are accepted through the slice-based V8 FFI (`skyrim_compile_program_v8`). Functions larger than 256 instructions use 2-level chunked `br_table` dispatch (128 instructions per chunk). Programs end in an explicit or synthesized `RETURN`. Jump targets must be instruction indices inside the function. Loops still need an execution budget from the host.

The Rust backend also supports two read-only host operations. The direct CALLMETHOD (23) getters operate on `self` on known classes. PEX uses the declared parent and the packed adapter uses the resolved function object name. Supported reads are Quest.GetStage/GetCurrentStageID, Quest.IsStageDone/GetStageDone, Quest.IsCompleted, GlobalVariable.GetValue and ObjectReference or Actor.GetPositionZ. PROPGET (28) accepts scalar properties on `self` using the active instance and the host's lowercase FNV-1a hash. Both require a local destination. The module imports only the callbacks it needs from `env`. The loader must supply those callbacks.

String parameters, locals, literals and results support assignment (including `None`), case-insensitive equality (`host_str_eq`), truthiness (`len != 0`), casts (`Int`/`Float`/`Bool`/`Object`/`None` <-> `String`), STRCAT (27), and self properties. PROPSET (29) accepts `Int`, `Float`, `Bool`, `String`, `Object`, `Array`, and `None` values on `self`, member, or local object receivers. A host failure traps. Replaying a function after a write could duplicate side effects.

Array instructions 30–35 support creation, length, indexed reads and writes, Find and RFind for Int[], Float[], Bool[] and String[]. Array parameters, locals and results use host handles. Assignment copies a handle. Indices, lengths and search starts must be Int. The element type must match exactly. The host implements allocation, bounds handling and search semantics. Object arrays use element ID 1 and host tag 5 for object values. Packed member arrays pass negative member indices to the host. The packed comparison uses an Int[] fixture. Synthetic PEX tests check the callback arguments for all four types.

CALLPARENT (24) and CALLSTATIC (25) accept up to 32 typed arguments and a local or discarded destination. The disk reader requires an instance function with a declared parent for CALLPARENT. Synchronous modules import `host_call_native_method` for parent calls and `host_call_native_static` for static calls. In [resumable mode](../development/setup.md) both instructions default to `host_suspend_call`. The host can select the corresponding synchronous import for individual calls at compile time. Selected self getters and property accesses still run synchronously. A host must choose which callees to allow.

Synthetic tests now exercise all 36 opcode shapes within these limits. The packed tests compare a trace followed by a parent call, a wait with a retained local and a loop with two suspensions. A mixed fixture checks that a static read runs once before a wait and a parent read runs once after it. These paths have standalone evidence only. The Windows Rust probe remains restricted to RustPortProbe.Run. The [resumable reader](../../crates/papyrus-pex/src/lib.rs) also emits generic calls on self and local objects. The packed adapter adds member receivers. Object handles are opaque 32-bit values. The VM owns type resolution, state changes, event ordering and handle lifetimes. A synthetic host accepts GoToState and returns the state on GetState. The compiler does not implement a Papyrus state machine or read multiple named states from disk. Named array property reads suspend for host resolution. Writes use the existing property callback.

The Phase B interpreter comparison covers the integer sum loop. Invalid casts (such as `Array -> Int`, `Object -> Int`, `Int -> Object`, or any `-> Array`), unsupported raw types, and writes to read-only `mem(0)` (`self`) are rejected with a single unsupported status. Offline Wasm execution tests cover all 36 opcodes (`0..=35`) and OpenPapyrus 1.1.4 parity semantics across three entry paths: Rust IR/Wasmtime (`crates/wasm-runtime/tests/opcode_conformance.rs`, `host_execution.rs`), C++ packed bytecode (`tests/translator.cpp`, `tests/rust_bridge.cpp`), and `.pex` binary conversion (`tests/test_rust_port.py`). No retail interpreter trace or full VM equivalence is claimed without an in-game run.

The [PEX tests](../../tests/test_rust_port.py) execute synthetic functions under Wasmtime with fuel. The packed adapter and Rust host runtime are tested in `tests/translator.cpp`, `tests/rust_bridge.cpp`, `crates/wasm-runtime/tests/host_execution.rs`, and `crates/wasm-runtime/tests/opcode_conformance.rs`. The table below summarizes current Rust translation boundaries.

| ID | Opcode | Fixed | Translation boundary |
| ---: | --- | ---: | --- |
| 0 | NOP | 0 | No-op |
| 1 | IADD | 3 | i32 addition |
| 2 | FADD | 3 | f32 addition |
| 3 | ISUB | 3 | i32 subtraction |
| 4 | FSUB | 3 | f32 subtraction |
| 5 | IMUL | 3 | i32 multiplication |
| 6 | FMUL | 3 | f32 multiplication |
| 7 | IDIV | 3 | Guarded i32 division (skips store on 0; wraps `INT32_MIN / -1`) |
| 8 | FDIV | 3 | Guarded f32 division (skips store when `!(|rhs| >= 0.0001f)`) |
| 9 | IMOD | 3 | Guarded i32 remainder (skips store on 0) |
| 10 | NOT | 2 | Logical negation of `Int`, `Float` (`\|v\| >= 0.0001f`), `Bool`, `String`, `Object`, `Array` (`length > 0`), or `None` truthiness |
| 11 | INEG | 2 | Checked local i32 negation with wraparound |
| 12 | FNEG | 2 | f32 negation |
| 13 | ASSIGN | 2 | Local/member assignment (`Int`, `Float`, `Bool`, `String`, `Object`, `Array`, `None`), including `mem(0)` (`self`) reads, `mem(1)` (`::State`) string reads/writes, string literal member writes, and `host_write_member_arr` |
| 14 | CAST | 2 | Scalar conversions (`Int`, `Float`, `Bool`), `String -> Int`/`Float`, `Int`/`Float`/`Bool`/`Object`/`String`/`None` to `String`, any value to `Bool`, and `Object -> Object` (`host_obj_cast` via `VirtualMachine::CastObject`) |
| 15 | CMP_EQ | 3 | `Int`/`Bool`/object equality, `Float` equality within `0.0001f`, `None` checks (`handle == 0`), array equality (`host_array_eq`), and case-insensitive `String` equality (`host_str_eq`) |
| 16 | CMP_LT | 3 | `Int` signed wrapping `<` and `Float` `< -0.0001f` difference |
| 17 | CMP_LTE | 3 | `Int` signed wrapping `<=` and `Float` `<= 0.0001f` difference |
| 18 | CMP_GT | 3 | `Int` signed wrapping `>` and `Float` `> 0.0001f` difference |
| 19 | CMP_GTE | 3 | `Int` signed wrapping `>=` and `Float` `>= -0.0001f` difference |
| 20 | JMP | 1 | `loop` + `br_table` CFG dispatch |
| 21 | JMPT | 2 | Branch if truthy (`Variable::IsTruthyValue()` across all slot types and `None`) |
| 22 | JMPF | 2 | Branch if falsy (`Variable::IsTruthyValue()` across all slot types and `None`) |
| 23 | CALLMETHOD | 3 | Fast paths, sync native VM fallback, or single-stack OSR deoptimization at the suspending call's bit offset |
| 24 | CALLPARENT | 2 | Sync native VM fallback against parent `ObjectTypeInfo`, or single-stack OSR deoptimization |
| 25 | CALLSTATIC | 3 | Sync native VM fallback, or single-stack OSR deoptimization |
| 26 | RETURN | 1 | Final, early, or synthesized trailing `RETURN` (`Int`, `Float`, `Bool`, `String` including literals, `Object`, `Array`, `None`) |
| 27 | STRCAT | 3 | Guest linear-memory string concatenation (`(ptr << 16) | len`) |
| 28 | PROPGET | 3 | Sync `self` auto-properties / `AutoReadOnly` / `RETURN mem(k)` getters; OSR deoptimization for non-auto getters, member/local receivers, and `Array` returns |
| 29 | PROPSET | 3 | Auto-property writes (`Int`, `Float`, `Bool`, `String`, `Object`, `Array`, `None`) on `self`, local, or member objects, plus `GlobalVariable.value`; non-auto setters stay on OpenPapyrus |
| 30 | ARRAY_CREATE | 2 | VM array allocation (`Int[]`, `Float[]`, `Bool[]`, `String[]`, `Form[]`); typed non-`Form` object arrays stay on OpenPapyrus |
| 31 | ARRAY_LENGTH | 2 | Array length read (`loc` or `mem(k)` array; returns `0` on `None`) |
| 32 | ARRAY_GETELEMENT | 3 | Bounds-checked element read (`Int`, `Float`, `Bool`, `String`) |
| 33 | ARRAY_SETELEMENT | 3 | Bounds-checked element write (`Int`, `Float`, `Bool`, `String`) |
| 34 | ARRAY_FINDELEMENT | 4 | Array forward search (`Int`, `Float`, `Bool`, `Object`, `String`) |
| 35 | ARRAY_RFINDELEMENT | 4 | Array reverse search (`Int`, `Float`, `Bool`, `Object`, `String`) |

The [opcode order](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexInstruction.h#L14-L53) and [operands](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexFunctionBuilder.h#L30-L83) come from Caprica. Compare with the [OpenPapyrus dispatch switch](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L264-L427). The source PEX indices are distinct from the VM's packed instruction positions.

[G07 and G08](../research/phase-e/README.md) cover different scopes. G07 replayed 2,326 cases for `Probe.Sum` and `Probe.Affine`. G08 exercised selected scalar functions, including mixed numeric parameters, guarded division, cache separation and early-return fallback. These cases do not prove every opcode or boundary value matches Skyrim.

In-game testing on AE 1.6.1170 with OpenPapyrus AE 1.1.4 (2026-12-31, 115-plugin load order with SkyUI/MCM, USSEP, RaceMenu, Survival Mode, and benchmarks) verified **0** Wasm aborts, **0** Papyrus argument/type errors, and **0** `Attempting to save callback that cannot be saved` errors across Save and Load with [single-stack OSR deoptimization](../architecture/decisions/0002-osr-deoptimization.md). Earlier testing on OpenPapyrus AE 1.1.0 is archived in the [heavy-modlist report](heavy-modlist-2026-12-18.md).

Note on division guards: OpenPapyrus logs a VM error and skips `StoreVariable` on `IDIV`/`IMOD` by zero and on `FDIV` when `!(std::fabs(rhs) >= 0.0001f)`. The standalone WASM translator mirrors skipping the destination write without emitting VM error logs, and guards `INT32_MIN / -1` to prevent a WebAssembly trap. Float comparisons use OpenPapyrus's `FLOAT_MINIMUM` (`0.0001f`) tolerance.

The INEG model follows OpenPapyrus 1.1.0, whose handler multiplies an
integer by -1 and whose build preset enables signed wraparound. The standalone
translator emits i32 subtraction from zero. The interpreter and the Caprica
fixture agree at both signed boundaries, including -2147483648 mapping to
itself. Skyrim VM equivalence still requires an in-game trace.
[Handler](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L831-L852) · [Preset](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/CMakePresets.json#L100)

For the integer comparison instructions (IDs 16–19), OpenPapyrus 1.1.0+ and the Rust compiler (`crates/papyrus-wasm/src/program.rs`) compare the signed 32-bit wrapping difference against zero (`i32.sub`, `i32.const 0`, `i32.{lt,le,gt,ge}_s`). The CompareInt fixture, `host_execution` tests, and `TestIntDivModAndWraparoundCmp` verify equality and wraparound across the signed boundary.
[Integer comparison helper](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L30-L46) · [Handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L992-L1103)
