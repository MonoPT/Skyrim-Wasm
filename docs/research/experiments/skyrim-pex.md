# Skyrim PEX and the OpenPapyrus interpreter

14 December 2026 · [Source map](../upstream/README.md)

**Decode the file into a list of typed instructions before generating WASM.** Resolve branches against that list. Keep the original instruction number for diagnostics. Start with a function that only reads integer parameters and locals, performs bounded arithmetic and returns an integer.

## What is in the file

[Caprica's reader and writer](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexFile.cpp#L79-L135) and [Champollion's reader](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L55-L116) distinguish Skyrim's big-endian data from later formats. The examples below use Skyrim 3.2, game ID 1. Restrict initial tests to this combination.

1. Read magic bytes FA 57 C0 DE, two version bytes, a 16-bit game ID, an eight-byte timestamp and three length-prefixed strings for source, user and computer. Omit machine and user names from published logs.
2. Read the string table, optional debug section, user flags and objects. String references are 16-bit indices. [Objects](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L220-L249) contain a name, size, parent, documentation, flags, initial state, variables, properties and states. Include property accessors when enumerating functions.
3. [Function bodies](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L379-L388) describe the return type, documentation, flags, parameters, locals and instructions. [Each instruction](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L410-L443) starts with one opcode byte. Decode the fixed operands for that opcode. Calls then carry a tagged integer count followed by the actual arguments. Check counts against remaining input before allocating.
4. [Value tags](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.cpp#L597-L633) distinguish None, identifier, string, integer, float and boolean. A name and a literal can reference the same table entry but mean different things. Resolve local, parameter and member accesses before deciding which instructions can run independently.

## A reproducible reader check

Built the pinned Champollion Pex sources on Linux with GCC in C++20 mode. The direct compile lacked declarations for memset and case-insensitive string comparisons. Supplying the cstring and strings.h headers with the compiler's -include option allowed the reader harness to link without editing upstream.

Constructed three 106-byte files. Each contained one object, one unnamed state and a global function Get with no parameters or locals. The following is the complete input for 41 in hexadecimal.

```text
fa 57 c0 de 03 02 00 01 00 00 00 00 00 00 00 00
00 09 50 72 6f 62 65 2e 70 73 63 00 00 00 00 00
04 00 00 00 05 50 72 6f 62 65 00 03 49 6e 74 00
03 47 65 74 00 00 00 00 01 00 01 00 00 00 2b 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 00
00 00 01 00 03 00 02 00 00 00 00 00 00 02 00 00
00 00 00 01 1a 03 00 00 00 29
```

Pass the bytes to FileReader::read. Inspect object 0, state 0, function 0, instruction 0, argument 0 with getInteger(). The last six bytes encode RETURN, the integer tag and the signed value. Changing only the final four bytes produced these results.

| Bytes | Instructions decoded | Integer decoded |
| --- | ---: | ---: |
| 00 00 00 29 | 1 | 41 |
| 00 00 00 00 | 1 | 0 |
| FF FF FF F9 | 1 | -7 |

This validates synthetic parsing only. Champollion skips the object size field. A second run with that size increased by four produced the same values. Reader acceptance alone cannot establish that the game accepts a file.

One discrepancy needs a separate test. The reversed magic for this example is 0xDEC057FA, as in [Champollion](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Pex/FileReader.hpp#L25-L33). [Caprica](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexFile.h#L31-L32) declares 0xDE57C0FA for its comparison. Verify the pinned Caprica reader on compiler output before relying on a round trip. Caprica was inspected only.

## Instruction coverage and risks

[Caprica's enum](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexInstruction.h#L14-L74) defines 36 Skyrim opcodes, numbered in decimal below. Its [game-specific check](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/Caprica/pex/PexInstruction.cpp#L98-L111) rejects later additions. These are proposed test groups, not claims of support.

| Opcodes | Proposed treatment |
| --- | --- |
| 0 NOP, 1–6 integer and float add, subtract, multiply | Start with bounded integers. Check overflow and single-precision behavior independently. |
| 7–9 IDIV, FDIV, IMOD | Preserve diagnostics and destination state. Direct WASM division can trap or produce a different value. |
| 10–14 NOT, INEG, FNEG, ASSIGN, CAST | Check truth conversion, minimum signed integer and destination type. Only copy values directly when types and storage are known. |
| 15–19 comparisons | Start with integer comparisons. [Float comparison](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L35-L53) uses a tolerance. |
| 20–22 JMP, JMPT, JMPF | Resolve signed instruction offsets, validate targets and identify loops. Test both outcomes and a backwards branch. |
| 23–25 method, parent and static calls | Leave target selection, frame ownership and suspension with the VM initially. |
| 26 RETURN | Deliver one typed result through the existing VM return path. |
| 27 STRCAT, 28–29 properties, 30–35 arrays | Defer until string lifetime, accessor calls, aliasing, indexing and error behavior have tests. |

[Champollion computes jump targets](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/Decompiler/AsmCoder.cpp#L241-L273) by adding the offset to the current instruction index. A branch at 7 with offset -3 lands at 4. OpenPapyrus [packs instructions during linking](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/LinkerProcessor.cpp#L948-L957), [reads six opcode bits](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L254-L268) and [seeks within the packed stream](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L1103-L1138). Never reuse a PEX offset as a VM bit position.

[Division handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L720-L810) report zero integer divisors without storing a new result. FDIV requires an absolute divisor at least [0.0001f](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Util.h#L10-L10). Test 0, ±0.00005 and ±0.0001 with a prefilled destination. Check both the resulting value and error log.

## Reuse and next experiment

[Caprica](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/LICENSE#L1-L10) carries the MIT license. Preserve its notice when reusing covered code. [Champollion](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/LICENSE#L1-L10) ships LGPL v3 terms. Keep it as an independent test tool while reviewing any proposed redistribution. No upstream code or binaries were added.

Next, run a standalone Wasmtime experiment with integer arithmetic and a bounded loop. Compare results with explicit expected values, measure compilation separately from repeated execution and test interruption. Keep in-game equivalence as a separate milestone.
