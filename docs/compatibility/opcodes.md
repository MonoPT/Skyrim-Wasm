# Skyrim 3.2 instruction coverage

17 December 2026 · [R22–R25 findings](../research/phase-f/README.md) · [Inspector](../../tools/pex_info.py) · [C++ translator](../../src/runtime/pex_translator.cpp) · [Phase B compiler](../research/phase-b/compiler.py)

The inspector recognizes all 36 Skyrim opcode layouts. The C++ translator (`src/runtime/pex_translator.cpp`) accepts all 36 opcodes (`Int`, `Float`, `Bool`, `String`, `Object`, and `Array` parameters/locals/members/returns, plus `None`), with a general `br_table` CFG relooper and a resumable state-machine mode (`TranslateResumableFunction`) for latent and Papyrus-to-Papyrus calls. Each row gives the number of fixed operands. Calls also have a tagged argument count and argument values. Reading an instruction does not prove execution matches Skyrim.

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
| 10 | NOT | 2 | Logical negation of Int, Bool, or Float truthiness |
| 11 | INEG | 2 | Checked local i32 negation with wraparound |
| 12 | FNEG | 2 | f32 negation |
| 13 | ASSIGN | 2 | Checked local/member assignment (`Int`, `Float`, `Bool`, `String`) |
| 14 | CAST | 2 | Checked scalar conversions (`Int`, `Float`, `Bool`) and scalar-to-`String` |
| 15 | CMP_EQ | 3 | `Int`/`Bool` equality and `Float` equality within `0.0001f` |
| 16 | CMP_LT | 3 | `Int` signed `<` and `Float` `< -0.0001f` difference |
| 17 | CMP_LTE | 3 | `Int` signed `<=` and `Float` `<= 0.0001f` difference |
| 18 | CMP_GT | 3 | `Int` signed `>` and `Float` `> 0.0001f` difference |
| 19 | CMP_GTE | 3 | `Int` signed `>=` and `Float` `>= -0.0001f` difference |
| 20 | JMP | 1 | Validated loop back edges and structured `else` jumps |
| 21 | JMPT | 2 | Structured forward `if` branches and loop exits |
| 22 | JMPF | 2 | Structured forward `if` branches and loop exits |
| 23 | CALLMETHOD | 3 | `CommonLibSSE-NG` fast paths + synchronous native VM fallback (`GetIsNative() && !GetIsLatent()`) |
| 24 | CALLPARENT | 2 | Synchronous native VM fallback against parent `ObjectTypeInfo` |
| 25 | CALLSTATIC | 3 | Synchronous native VM fallback (`GetIsNative() && !GetIsLatent()`) |
| 26 | RETURN | 1 | Final, early, or synthesized trailing `RETURN` (`Int`, `Float`, `Bool`, `None`) |
| 27 | STRCAT | 3 | Guest linear-memory string concatenation (`(ptr << 16) | len`) |
| 28 | PROPGET | 3 | Auto-properties, `AutoReadOnly` literals, and `RETURN mem(k)` getters (`Int`, `Float`, `Bool`, `String`) |
| 29 | PROPSET | 3 | Auto-property writes (`Int`, `Float`, `Bool`, `String`, `Object`, `Array`, `None`) on `self`, local, or member objects |
| 30 | ARRAY_CREATE | 2 | VM array allocation (`Int[]`, `Float[]`, `Bool[]`, `String[]`) |
| 31 | ARRAY_LENGTH | 2 | Array length read (`loc` or `mem(k)` array; returns `0` on `None`) |
| 32 | ARRAY_GETELEMENT | 3 | Bounds-checked element read (`Int`, `Float`, `Bool`, `String`) |
| 33 | ARRAY_SETELEMENT | 3 | Bounds-checked element write (`Int`, `Float`, `Bool`, `String`) |
| 34 | ARRAY_FINDELEMENT | 4 | Array forward search (`Int`, `Float`, `Bool`, `Object`, `String`) |
| 35 | ARRAY_RFINDELEMENT | 4 | Array reverse search (`Int`, `Float`, `Bool`, `Object`, `String`) |

The [opcode order](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexInstruction.h#L14-L53) and [operands](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexFunctionBuilder.h#L30-L83) come from Caprica. Compare with the [OpenPapyrus dispatch switch](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L264-L427). The source PEX indices are distinct from the VM's packed instruction positions.

[G07 and G08](../research/phase-e/README.md) cover different scopes. G07 replayed 2,326 cases for `Probe.Sum` and `Probe.Affine`. G08 exercised selected scalar functions, including mixed numeric parameters, guarded division, cache separation and early-return fallback. These cases do not prove every opcode or boundary value matches Skyrim.

The translator requires scalar parameters, locals and return values, initialized reads and supported structured control flow. Recognizing an instruction in the inspector alone does not make it eligible.

Note on division guards: OpenPapyrus logs a VM error and skips `StoreVariable` on `IDIV`/`IMOD` by zero and on `FDIV` when `!(std::fabs(rhs) >= 0.0001f)`. The standalone WASM translator mirrors skipping the destination write without emitting VM error logs, and guards `INT32_MIN / -1` to prevent a WebAssembly trap. Float comparisons use OpenPapyrus's `FLOAT_MINIMUM` (`0.0001f`) tolerance.

The INEG model follows OpenPapyrus 1.1.0, whose handler multiplies an
integer by -1 and whose build preset enables signed wraparound. The standalone
translator emits i32 subtraction from zero. The interpreter and the Caprica
fixture agree at both signed boundaries, including -2147483648 mapping to
itself. Skyrim VM equivalence still requires an in-game trace.
[Handler](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L831-L852) · [Preset](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/CMakePresets.json#L100)

For the integer comparison instructions (IDs 16–19), both OpenPapyrus 1.1.0 and the C++ translator compare the signed 32-bit wrapping difference against zero (`i32.sub`, `i32.const 0`, `i32.{lt,le,gt,ge}_s`). The CompareInt fixture and `TestIntComparisonsWraparound` verify equality and wraparound across the signed boundary.
[Integer comparison helper](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L30-L46) · [Handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L992-L1103)
