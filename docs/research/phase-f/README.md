# Phase F · Standalone tools and compatibility research

14 December 2026 · [Setup](../../development/setup.md) · [Opcode coverage](../../compatibility/opcodes.md) · [Game validation](../phase-e/README.md)

**The developer loop runs without a game installation.** The [hosted checks](https://github.com/MonoPT/Skyrim-Wasm/actions/runs/49316695601) passed on Ubuntu 24.04 and Windows Server 2022. The Windows cross-build also ran under Wine. OpenPapyrus still fails its own compiler check, so the results below cannot establish Skyrim compatibility.

## Infrastructure

| Task | Result |
| --- | --- |
| F01 | Xmake builds the [C++20 replay program](../../../tools/replay.cpp) and registers a smoke test. |
| F02 | Pinned wheels and native archives install under .tools. Downloads are verified against SHA-256. A changed archive failed the regression test. |
| F03 | Zig 0.14.1 produced a Windows x64 replay executable. Wine 10 ran both generated modules with the Windows Wasmtime DLL. This does not resolve the upstream clang-cl failure. |
| F04 | One command decodes the Phase B fixture, computes expected outputs, generates WASM and executes the native runner. Separate commands inspect PEX and WASM, benchmark the loop and compile fresh PSC files. |
| F05 | The default suite includes the Phase A isolation tests, Phase B verification and cache tests, native smoke and replay, and developer tool regressions. |
| F06 | Both jobs passed doctor, setup and check on commit df83a67. The Windows job built the native runner with the Visual Studio toolchain. |
| F07 | Ruff, clang-format, clang-tidy and rustfmt run alongside the existing justfile checks. |
| F08–F09 | `just dist` stages `SKSE/Plugins/{Skyrim-Wasm.dll, wasmtime.dll, skyrim-wasm-guest.wasm}` under `dist/`, and `just deploy` copies them to `SKYRIM_WASM_MO2_MOD`. |

## R22 · Differential testing

The [runner](../../../tools/lab.py) uses the Phase B Python instruction interpreter for expectations. The compiler shares its decoder. The native runner compiles the corresponding WASM with the Wasmtime C API 48.0.11 and calls the exported run function. The fixed fixture has no imports. Each invocation gets five million fuel units. A missing result or value mismatch fails the process.

| Function | Inputs | Linux | Windows under Wine | Native Windows |
| --- | --- | ---: | ---: | ---: |
| Sum | −64 through 256, 1,000, 10,000 and 65,536 | 324 matched | 324 matched | 324 matched |
| Affine | 2,000 seeded inputs and both signed 32-bit limits | 2,002 matched | 2,002 matched | 2,002 matched |

A second, synthetic trace computed outputs by formula and passed the full comparator. Regression tests reject missing or duplicate inputs, changed PEX digests, wrong results, unexpected errors, side effects and duplicate completions. The [trace guide](../../development/setup.md#comparing-an-actual-vm-trace) describes the input and recording requirements.

**Verified for `Probe` (2026-12-15).** All 2,326 R22 cases (`324` `Sum`, `2,002` `Affine`) ran in Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0 (`OpenPapyrus.dll` `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`) with 0 Papyrus errors, matching both the Phase B interpreter and the standalone Wasmtime C API. General non-`Probe` scripts remain open (`G08`). Never substitute Python results for a game capture.

## R23 · Instruction coverage

The [matrix](../../compatibility/opcodes.md) lists all 36 Skyrim layouts and eight translatable operations. The independent inspector handles debug line tables, fields, accessors, states and variable-length calls. Tests exercised each layout synthetically and rejected all 709 truncated prefixes of the stored fixture. A fresh Caprica build provided real method, static and parent calls, array operations, a property write and a named state. This is structural coverage. The reader does not perform type checking, resolve external scripts or prove a branch is safe to translate.

## R24 · Strings, arrays and objects

The pinned [comparison helper](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L15-L88) defines several cases where directly comparing guest values would give the wrong answer.

| Value | Observed source behavior | Test to run in Skyrim |
| --- | --- | --- |
| String | Comparison uses _stricmp. CommonLib stores BSFixedString values. | Compare empty, mixed-case and non-ASCII strings. Capture the effective runtime and locale. |
| Object | The same pointer compares equal. Distinct non-null objects can match through the same nonempty handle. Two distinct objects with empty handles differ. | Compare aliases, two script-only instances, None and deleted or rebound references. |
| Array | Null and empty arrays compare equal. Non-null arrays are compared by size and elements under locks. | Compare separate arrays with equal contents, then mutate one through an alias and compare again. |
| Indexing | The [handlers](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L1220-L1455) reject negative sizes and sizes above 65,536 before allocation. Array length returns zero for a null array. | Check zero, boundary and excessive lengths, both invalid indices, destination preservation and error count. Passing the size check alone cannot prove allocation succeeds. |

[Variable assignment and cleanup](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/src/RE/V/Variable.cpp#L371-L429) copy and destroy smart references for objects and arrays. Preserve aliasing and retain references on the owner while a request is live. Measure release after completion, cancellation and reload. The cloud tests did not measure VM reference counts.

## R25 · Inheritance, states and dispatch

[GetMemberMethod](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L3200-L3225) walks the type and its ancestors for the requested state. If that search fails and the state was named, it retries from the original type in the empty state. The [call decoder](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L119-L210) selects the parent for a parent call. [AttemptFunctionCall](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2415-L2468) distinguishes members, static functions and property accessors. Missing methods and accessors have observable errors.

[ValueBase](../../../tests/ValueBase.psc) declares Counter and two Read implementations. [ValueChild](../../../tests/ValueChild.psc) overrides Read, calls Parent.Read and exercises a virtual call after writing through an array alias. Caprica 0.3.0 produced an auto-property backing field, two distinct states, CALLPARENT, CALLMETHOD, PROPSET, CMP_EQ and array operations. The [fixture check](../../../tools/verify_fixtures.py) verifies the emitted structure. No guest translation was added for those operations.

On a ValueChild target in the empty state, test the prediction that Exercise writes 9 and returns 10. Activate the inherited Active state and check whether the base implementation wins and returns 17. Repeat with an explicit accessor and record setter effects and call order. Confirm the type lookup implementation, state transitions and parent behavior in the live VM before caching dispatch decisions. Never key a resolved call by function name alone.
