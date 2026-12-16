# Skyrim-Wasm research

**Phase E has recorded in-game results.** The baseline is Steam Skyrim 1.6.1170, SKSE 2.2.6 and OpenPapyrus AE 1.1.0. G10 and G11 remain deferred. See the [alignment audit](../development/alignment-audit.md) for open correctness and build issues.

[Developer setup](../development/setup.md) · [Phase F results](phase-f/README.md) · [Current integration plan](../proposals/integration.md) · [Original proposal](../proposals/README.md) · [Phase E results](phase-e/README.md) · [Distribution review](phase-d/distribution.md)

## Initial investigations

| Investigation | Main finding |
| --- | --- |
| [OpenPapyrus source map](upstream/README.md) | The VM already manages nested frames, immediate returns, latent completion and saves. Compare one nested return before changing dispatch. The pinned alandtse CommonLib fork exposes the required stack methods. |
| [skyrim-rs reference notes](upstream/skyrim-rs.md) | Read-only reference for SE 1.7.104 VM threading, latent completion and save/load event timing. MPL-2.0 Exhibit B prohibits copying code into GPL-3.0 Skyrim-Wasm. |
| [Upstream Linux build](experiments/openpapyrus-cross-build.md) | Export VCPKG_ROOT before CMake expands the presets. Keep upstream CMake settings separate from Skyrim-Wasm’s Xmake project. Phase E reached compiler detection. |
| [Skyrim PEX](experiments/skyrim-pex.md) | Decode typed instructions and branch targets before translation. Check the Skyrim format explicitly and retain the original instruction positions for diagnostics. |
| [Initial Wasmtime experiment](experiments/wasmtime.md) | A waiting host call and another runnable guest made progress on one thread using separate stores. This motivated the scheduling and memory experiments. |

## [Phase A · Runtime feasibility](phase-a/README.md)

| Topic | Main finding |
| --- | --- |
| R01 · Waiting calls | Tests reached 2,048 suspended calls. Instance and memory costs depend on allocation strategy and pages touched. Bound the number of live stores. |
| R02 · Scheduling | A single owner handled cancellations and duplicate or stale completions. Fuel yields allowed short calls to finish while busy loops were still running. |
| R03 · Persistence | A fresh process restored explicit state and returned 42. A pending operation needs a documented replay policy. A live WASM stack is unsuitable as a portable save. |
| R06 · C++ and Rust | A versioned C interface passed ownership, bounds and panic tests. Borrow memory only during synchronous calls and copy anything required after suspension. |
| R10 · Isolation | Import checks, store limits and fuel covered distinct failures. Limit native work and queue growth independently. |

## [Phase B · PEX translation](phase-b/README.md)

| Topic | Main finding |
| --- | --- |
| R04 · Compilation | Caprica generated a Skyrim fixture. A restricted decoder and translator converted integer arithmetic and a structured loop to WASM. |
| R05 · Behavior | Sum matched 324 inputs and Affine matched 2,000. Invalid inputs and fuel exhaustion were tested. OpenPapyrus remains the required in-game reference. |
| R07 · Selection | Only two of six fixture functions qualified. Keep selection explicit while division, indirect calls and VM state remain unsupported. |
| R08 · Caching | Portable WASM survived process restart. Cache identity must include the effective script, function, compiler, runtime, target and relevant settings. |
| R09 · Handles | Opaque tickets protected object identity across drops and invalidation. The VM owner must revalidate access and type before use. |
| R13 · Timing | The WASM loop first beat the small reference interpreter at 16 sampled iterations. Frequent native callbacks erased the advantage. This does not predict Skyrim frame times. |

## [Phase C · Guest development](phase-c/README.md)

| Topic | Main finding |
| --- | --- |
| R11 · Host API | At 256 values a batched snapshot read took about 0.4 µs versus 17–37 µs for individual callbacks. Batch only when ordering and observable behavior permit it. |
| R12 · Languages | WAT, Rust, C++ and AssemblyScript shared one core contract. C# called one custom import through a separate .NET 8 WASI console build. |
| R14 · Extension interface | A Linux library accepted a versioned callback table and rejected mismatches and stale delivery. The actual SKSE handshake remains untested. |
| R17 · Diagnostics | LLVM resolved an intentional trap to line 40. An extra wasm-opt pass produced an incorrect line. Check known source locations on the final artifact. |
| R18 · Packages | Two local packages resolved in dependency order. Eleven invalid cases were rejected. Keep host permissions separate from requested imports. |

## [Phase D · Build and distribution](phase-d/README.md)

| Topic | Main finding |
| --- | --- |
| R15 · Xmake | Linux built a Windows callback DLL and caller. Wine loaded the DLL and created a Wasmtime engine. Verify the actual plugin ABI separately on Windows. |
| R16 · Runtimes | Wasmtime, wasm3 and V8 passed the read and trap comparison. The wasm3 yield hook ran only once in a million-iteration loop. Wasmtime remains the first candidate for bounded execution. |
| R19 · Licensing | Skyrim-Wasm uses the [same GPL version 3 text as OpenPapyrus](../../LICENSE). The alandtse fork has its own GPL exceptions. Review corresponding source and notices for the final linked build. |
| R20 · Reuse | Reuse VM ownership, CommonLib plugin metadata and the existing fixtures. Record source versus prebuilt dependencies and inspect what the packaging rules install. |
| R21 · Automation | Clean and cached local checks passed. Hosted CI and a controlled game runner remain proposed. Keep private game assets out of hosted jobs. |

## [Phase E · Game validation](phase-e/README.md)

| Gates | Evidence and limits |
| --- | --- |
| G01–G03 | G01 was accepted by the user. G02 and G03 cover selected dispatch and Wasmtime execution. |
| G04–G06 | Latent calls, cancellation on load and a saved continuation completed in the recorded scenarios. |
| G07–G09 | Probe replay, selected scalar cases and [in-game benchmarks](../benchmarks/g09-in-game-benchmark.md) passed for the tested workloads. |
| G10–G11 | Multi-plugin integration and additional runtime pairs remain unverified. |
| G12 | Mixed workloads exercised trap recovery and asynchronous resumption. |

See the [validation record](phase-e/README.md) for inputs and outcomes. These results do not establish compatibility with arbitrary mods or saves.

## [Phase F · Development tools and compatibility](phase-f/README.md)

Xmake builds a standalone runner. The just recipes cover dependency setup, inspection, compilation, tests and benchmarks. Windows [distribution and MO2 deployment](../development/setup.md#distribution) use separate recipes.

| Topic | Main finding |
| --- | --- |
| R22 · Differential testing | 2,326 reference cases matched on Linux, native Windows and Wine. G07 covers Probe in Skyrim. New functions still require their own VM evidence. |
| R23 · Opcode matrix | All [36 formats](../compatibility/opcodes.md) are recognized for inspection. The C++ translator accepts 22 opcodes within eligible scalar functions. |
| R24 · Values and lifetime | Preserve case-insensitive comparison, nonempty handle identity, array aliasing and owner-managed references. |
| R25 · Dispatch | The VM searches ancestors in the requested state before retrying the empty state. New fixtures exercise parent and virtual calls, a named state and property writes. |
