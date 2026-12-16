# Skyrim 3.2 instruction coverage

16 December 2026 · [R22–R25 findings](../research/phase-f/README.md) · [Inspector](../../tools/pex_info.py) · [C++ translator](../../src/runtime/pex_translator.cpp) · [Phase B compiler](../research/phase-b/compiler.py)

The inspector recognizes all 36 Skyrim opcode layouts. The C++ translator (`src/runtime/pex_translator.cpp`) accepts 22 opcodes within an eligible scalar function (`Int`, `Float`, `Bool` parameters, locals, and return). Each row gives the number of fixed operands. Calls also have a tagged argument count and argument values. Reading an instruction does not prove execution matches Skyrim.

| ID | Opcode | Fixed | Translation boundary |
| ---: | --- | ---: | --- |
| 0 | NOP | 0 | Excluded |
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
| 13 | ASSIGN | 2 | Checked local assignment (`Int`, `Float`, `Bool`) |
| 14 | CAST | 2 | Excluded, VM conversion |
| 15 | CMP_EQ | 3 | `Int`/`Bool` equality and `Float` equality within `0.0001f` |
| 16 | CMP_LT | 3 | `Int` signed `<` and `Float` `< -0.0001f` difference |
| 17 | CMP_LTE | 3 | `Int` signed `<=` and `Float` `<= 0.0001f` difference |
| 18 | CMP_GT | 3 | `Int` signed `>` and `Float` `> 0.0001f` difference |
| 19 | CMP_GTE | 3 | `Int` signed `>=` and `Float` `>= -0.0001f` difference |
| 20 | JMP | 1 | Validated loop back edges and structured `else` jumps |
| 21 | JMPT | 2 | Structured forward `if` branches and loop exits |
| 22 | JMPF | 2 | Structured forward `if` branches and loop exits |
| 23 | CALLMETHOD | 3 | Excluded, virtual dispatch |
| 24 | CALLPARENT | 2 | Excluded, parent lookup |
| 25 | CALLSTATIC | 3 | Excluded, static dispatch |
| 26 | RETURN | 1 | Final scalar (`Int`, `Float`, `Bool`) return |
| 27 | STRCAT | 3 | Excluded, string ownership |
| 28 | PROPGET | 3 | Excluded, getter |
| 29 | PROPSET | 3 | Excluded, setter |
| 30 | ARRAY_CREATE | 2 | Excluded, VM allocation |
| 31 | ARRAY_LENGTH | 2 | Excluded, null handling |
| 32 | ARRAY_GETELEMENT | 3 | Excluded, bounds and destination |
| 33 | ARRAY_SETELEMENT | 3 | Excluded, aliasing and type checks |
| 34 | ARRAY_FINDELEMENT | 4 | Excluded, search semantics |
| 35 | ARRAY_RFINDELEMENT | 4 | Excluded, reverse search semantics |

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

**Known discrepancy for integer ordering (IDs 16–19).** The C++ translator emits direct signed comparisons. The [Phase B compiler](../research/phase-b/compiler.py) compares a wrapped difference with zero. See the [audit examples](../development/alignment-audit.md) before relying on extreme values.

For the integer comparison instructions, OpenPapyrus 1.1.0 compares the
signed interpretation of an unsigned subtraction against zero. The
CompareInt fixture verifies equality and wraparound across the signed boundary
within the existing structured loop restriction.
[Integer comparison helper](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L30-L46) · [Handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L992-L1103)
