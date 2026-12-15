# Skyrim 3.2 instruction coverage

14 December 2026 · [R22–R25 findings](../research/phase-f/README.md) · [Inspector](../../tools/pex_info.py) · [Translator](../research/phase-b/compiler.py)

The inspector recognizes all 36 Skyrim opcode layouts. The translator accepts twelve within a restricted function. Each row gives the number of fixed operands. Calls also have a tagged argument count and argument values. Reading an instruction does not prove execution matches Skyrim.

| ID | Opcode | Fixed | Translation boundary |
| ---: | --- | ---: | --- |
| 0 | NOP | 0 | Excluded |
| 1 | IADD | 3 | i32 addition |
| 2 | FADD | 3 | Excluded, float |
| 3 | ISUB | 3 | i32 subtraction |
| 4 | FSUB | 3 | Excluded, float |
| 5 | IMUL | 3 | i32 multiplication |
| 6 | FMUL | 3 | Excluded, float |
| 7 | IDIV | 3 | Excluded, diagnostics and exceptional inputs |
| 8 | FDIV | 3 | Excluded, float division |
| 9 | IMOD | 3 | Excluded, remainder edge cases |
| 10 | NOT | 2 | Excluded, truth conversion |
| 11 | INEG | 2 | Checked local i32 negation with wraparound |
| 12 | FNEG | 2 | Excluded, float |
| 13 | ASSIGN | 2 | Checked local assignment |
| 14 | CAST | 2 | Excluded, VM conversion |
| 15 | CMP_EQ | 3 | Excluded, type-specific comparison |
| 16 | CMP_LT | 3 | Sign of wrapping integer difference |
| 17 | CMP_LTE | 3 | Wrapping integer difference ≤ 0 |
| 18 | CMP_GT | 3 | Wrapping integer difference > 0 |
| 19 | CMP_GTE | 3 | Wrapping integer difference ≥ 0 |
| 20 | JMP | 1 | One validated loop back edge |
| 21 | JMPT | 2 | Excluded |
| 22 | JMPF | 2 | Matching loop exit |
| 23 | CALLMETHOD | 3 | Excluded, virtual dispatch |
| 24 | CALLPARENT | 2 | Excluded, parent lookup |
| 25 | CALLSTATIC | 3 | Excluded, static dispatch |
| 26 | RETURN | 1 | Final integer return |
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

Only self-authored Sum and Affine are replayed. The compiler requires one global integer argument and result, supported locals, initialized reads and a validated control-flow shape. Adding a reader entry never enables translation. In-game parity for all rows remains unverified.

The INEG model follows OpenPapyrus 1.1.0, whose handler multiplies an
integer by -1 and whose build preset enables signed wraparound. The standalone
translator emits i32 subtraction from zero. The interpreter and the Caprica
fixture agree at both signed boundaries, including -2147483648 mapping to
itself. Skyrim VM equivalence still requires an in-game trace.
[Handler](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L831-L852) · [Preset](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/CMakePresets.json#L100)

For the integer comparison instructions, OpenPapyrus 1.1.0 compares the
signed interpretation of an unsigned subtraction against zero. The
CompareInt fixture verifies equality and wraparound across the signed boundary
within the existing structured loop restriction.
[Integer comparison helper](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L30-L46) · [Handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/CodeTasklet.cpp#L992-L1103)
