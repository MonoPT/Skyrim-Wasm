# Phase D · Builds, runtime choices and distribution

14 December 2026 · [Proposal](../../proposals/README.md) · [Phase C](../phase-c/README.md) · [Pinned upstream revisions](../upstream/README.md)

**Keep Wasmtime for the first game experiment. Use Xmake for the extension and verify the actual plugin on Windows.** Linux built a Windows callback DLL and a C test program. Under Wine the program called the DLL and created a Wasmtime engine. The test did not load OpenPapyrus, SKSE or Skyrim. All files here are isolated research. The root recipes and distribution remain unchanged.

## R15 · What can be built on Linux?

[Xmake project](xmake.lua) · [Windows caller](windows.c) · [Archive checksums](artifacts.sha256)

| Experiment | Observation |
| --- | --- |
| Native Linux | Xmake compiled the Phase C C++ benchmark against the full Wasmtime 48.0.11 C API and built wasm3 from source. All 440 timing samples passed the original result and callback checks on both runs. These runs verified the build. Use Phase C for timing comparisons. |
| Windows x64 | An explicit Xmake target invoked Zig 0.14.1 for the GNU Windows ABI. The C++ callback library, C caller and upstream Wasmtime DLL all reported PE x86-64. The staged runtime matched the input byte for byte. |
| Wine 10 | The C caller dynamically resolved attach, request, finish and detach. It rejected a wrong version, observed ticket 17 and result 42, then rejected a request after detach. A separate call loaded the 22,243,840-byte Wasmtime DLL, created an engine and destroyed it. Exit status 0. |
| Missing dependency | With the runtime removed from a separate test directory, the callback test still passed. Loading Wasmtime failed with error 126 and the program exited 3. |
| Export inspection | Zig also exported _CRT_INIT, __mingw_module_is_dll, atexit and pcinit. Require an explicit export list and review it against the actual plugin ABI before release. |

The callbacks are synthetic. They do not execute guest code on Windows. The Linux benchmark does execute guests. The Windows test uses DLL names in an isolated directory. For deployment, decide how the plugin will locate its exact runtime and test another installed mod using a different version. The probe does not establish a safe production search path.

### Build pitfalls

- Zig's C driver could not locate the C++ standard header cstdint in the first test. The C++ driver compiled the existing extension unchanged. A successful GNU C ABI test does not establish MSVC C++ object layout, exception handling, runtime library compatibility or resource compilation.
- Xmake 3.0.1 did not expose assert or set_modes in the project description scope tested here. Its standard release rule defined NDEBUG, which triggered the benchmark's compile-time guard. The probe requests optimization explicitly and keeps assertions enabled. Keep test checks active in release CI.
- Wine returned 126 even with the correct DLL present. Loader tracing showed Wine's user32 dependency on zlib1.dll. Exposing the installed x64 libz-mingw-w64 1.3.1 directory through WINEPATH resolved the test environment. This is not a Skyrim mod dependency.
- Keep the extension build independent of the [OpenPapyrus build](../experiments/openpapyrus-cross-build.md). The latter still requires its own presets, Windows SDK, CRT, clang-cl, LLVM tools, vcpkg and CommonLib checkout. No SDK or game assets were obtained in this phase.

### Dependency resolution

The pinned [alandtse Xmake project](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/xmake.lua#L1-L57) declares Xmake 3.0.0 minimum, x64, C++23 and a Windows package for commonlib-shared. Both the Xmake recipe and [vcpkg overlay](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/cmake/ports/commonlib-shared/pin.cmake) reference def5f6c93db28d20307d8e55a62118fc1c4f0b6c. The downloaded archive matched the overlay's complete SHA-512. The recipe controls which REL headers are installed. Including an independent full REL tree could select the wrong definitions.

Do not assume both builds resolve every other dependency identically. Compare [CommonLib requirements](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/xmake.lua#L126-L143) with [OpenPapyrus vcpkg.json](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/vcpkg.json).

| Dependency | CommonLib Xmake request | OpenPapyrus vcpkg minimum |
| --- | --- | --- |
| DirectXMath | 2024.02 | 2025-04-03 |
| DirectXTK | 24.2.0 | 2025-10-27 |
| spdlog | v1.16.0 with wchar and std_format | 1.16.0 with wchar |
| Xbyak | v7.06 when enabled | 7.28 |
| rapidcsv | v8.92 when enabled | 8.90 |

These are declared requirements. No complete Windows dependency graph was resolved. Record actual versions, compiler, CRT, C++ standard, runtime variants, options and package repository revisions for each binary. Keep objects with allocator ownership inside their originating DLL. Test the real boundary with a matched MSVC toolchain before trying a mixed build.

## R16 · Runtime comparison

[Wasmtime](runtime.py) · [wasm3](interpreter.c) · [V8](engine.mjs) · [Bounded loop](loop.wat)

Each runtime ran the same four Phase C modules. For each guest, scalar and batch were checked at every integer from −1 through 257, followed by an intentional trap. That gives 6,216 read results and 12 traps per run. Both clean and repeat runs passed. No runtime was ranked by speed because the hosts use different languages.

| Runtime | Evidence and recommendation |
| --- | --- |
| Wasmtime Python 48.0.0 and native C API 48.0.11 | Python passed the comparison. The native harness separately verified batching. [Phase A](../phase-a/README.md) demonstrated fuel, interruption and suspended calls. Choose one pinned release for integration and repeat the tests against it. |
| wasm3 0.5.0 | The C interpreter passed all guest reads and unreachable traps. Its default yield mechanism did not provide a per-loop budget in our test. Keep it as a comparison tool for trusted fixtures. |
| V8 13.6.233.17-node.63, Node 24.22.3 | The JavaScript WebAssembly API passed the same checks. Useful as an independent test of generated modules. No native embedding, preemption or Skyrim integration was evaluated. |

**Scheduling result.** We replaced wasm3's weak [m3_Yield](https://github.com/wasm3/wasm3/blob/v0.5.0/source/m3_core.c#L21-L25) with a counter in the test executable. The guest returned 1 and 1,000,000 respectively. Each invocation called the hook exactly once. The [call handler](https://github.com/wasm3/wasm3/blob/v0.5.0/source/m3_exec.h#L109-L116) checks the hook. The [loop branches](https://github.com/wasm3/wasm3/blob/v0.5.0/source/m3_exec.h#L1185-L1208) do not. A host checking deadlines only there could miss an entire compute loop. This result applies to this version and fixture. No endless guest was run under the interpreter.

The comparison covers integer reads and traps. Deferred callbacks deliberately fail if invoked in the wasm3 or V8 tests. Repeat the Phase A fairness, memory, suspension and cancellation tests before proposing any runtime switch.

## R19 · Licensing and redistribution

See the [distribution review](distribution.md). The pinned alandtse fork has different terms from the older MIT fork. Its exceptions do not automatically apply to OpenPapyrus. The project subsequently adopted [OpenPapyrus’s license](../../../LICENSE). No binaries are distributed here.

## R20 · What to reuse

| Existing work | Recommended use | Constraint |
| --- | --- | --- |
| OpenPapyrus VM | Keep [frame completion, latent return and save ordering](../upstream/README.md) with the VM. | Verify an unchanged nested call before selecting a guest. |
| CommonLibSSE-NG | Use the pinned [plugin rule](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/xmake.lua#L534-L574) for metadata and install declarations in a Windows prototype. | Review SE, AE and VR settings explicitly. The rule adds both the target and symbol file to SKSE/Plugins. Its archive prefix is Data. Inspect the actual install tree separately from package output. |
| Wasmtime | Use the supported C API to test a narrow native interface. Compare against the [Rust static library experiment](../phase-a/bridge.rs) before committing to a deployment model. | Dynamic loading adds a runtime selection problem. The Windows static link and CRT combination remain untested. |
| Caprica and Champollion | Generate self-authored PEX fixtures and compare independent decoding with [Phase B](../phase-b/README.md). | Preserve source provenance. Round-trip decompilation cannot prove VM equivalence. |
| Phase C | Reused the C++ benchmark, callback library, guest modules, diagnostics and package tests without edits. | Keep test-only handles, error codes and package assumptions outside the production contract. |

CommonLib's [resolver](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/xmake.lua#L145-L205) checks for an adjacent prebuilt bundle and can download one on a clean release tag in GitHub Actions or when COMMONLIB_PREBUILT is set. Record whether each run used source or a bundle. Include the resolved archive hash in the build record. A matching source revision alone does not identify that choice.

## R21 · Reproducible checks and proposed CI

[Local runner](check.sh) · [Inputs](artifacts.sha256)

The runner was executed in a fresh copy and then repeated in the same directory. It checks all three runtimes, the native benchmark, Phase C line 40, all eleven package rejections, the three PE machine types, four required exports and the copied runtime. Separate negative tests rejected a modified archive (exit 1), a missing WIN_ROOT (2) and malformed WASM (1). Wine ran separately. No hosted workflow was enabled.

1. For each change, run just check on Linux and Windows. Today it checks the scaffold. Run the research suite separately on Linux with a job timeout. Fail on missing tools, changed checksums, traps at unexpected locations or guest result mismatches.
2. On a Windows x64 runner, run the caller in a fresh directory with only its declared files. Repeat without Wasmtime. Build the actual extension with MSVC once a target exists. Inspect the staged tree, DLL imports and exports, symbols, licenses and hashes. Compare a clean dependency build with a cached build.
3. Pin actions by commit and give checks read-only repository access. Cache downloads by hash, OS, compiler, target, CRT and build options. Recheck hashes after restore. Keep timing data as artifacts. Avoid a fixed speed threshold on shared runners.
4. Reserve Skyrim execution for a controlled machine with a licensed installation. Keep game files, saves, machine-specific paths and credentials out of hosted jobs. Never run unreviewed changes on that machine. Require a separate release decision before uploading packages.

### Reproduce on Linux x86-64

Use a disposable copy of the two sibling phase directories. Build outside the checkout. Install Xmake 3.0.1 (tested build 3350cc5), Zig 0.14.1, GCC/G++ 14.2, GNU binutils, Node 24.22.3 and the [Phase C prerequisites](../phase-c/README.md). Keep wasm-opt off PATH. Obtain the full Wasmtime [Linux](https://github.com/bytecodealliance/wasmtime/releases/download/v48.0.11/wasmtime-v48.0.11-x86_64-linux-c-api.tar.xz) and [Windows](https://github.com/bytecodealliance/wasmtime/releases/download/v48.0.11/wasmtime-v48.0.11-x86_64-windows-c-api.zip) C API archives, [wasm3](https://codeload.github.com/wasm3/wasm3/tar.gz/refs/tags/v0.5.0) and [commonlib-shared](https://codeload.github.com/libxse/commonlib-shared/tar.gz/def5f6c93db28d20307d8e55a62118fc1c4f0b6c). Save with the filenames in artifacts.sha256. The last archive is for source review only.

Run from the repository root with absolute paths. The two runtime roots contain include and lib. The wasm3 root contains source.

```sh
set -eu

manifest="$PWD/docs/research/phase-d/artifacts.sha256"
(cd /absolute/path/to/archives && sha256sum -c "$manifest")

export WASMTIME_ROOT=/absolute/path/to/linux-c-api
export WIN_ROOT=/absolute/path/to/windows-c-api
export WASM3_ROOT=/absolute/path/to/wasm3-0.5.0
export WASI_SDK_PATH=/absolute/path/to/wasi-sdk-25
export ASC=/absolute/path/to/node_modules/.bin/asc

lab=$(mktemp -d)
cp -R docs/research/phase-c docs/research/phase-d "$lab/"
cd "$lab/phase-d"

sh ../phase-c/build.sh "$lab/guests"
sh check.sh "$lab/guests"
sh check.sh "$lab/guests"

wine build/windows/probe.exe
```

The Wine step requires a working x64 prefix. For the negative control copy only probe.exe and extension.dll to another empty directory, ensure the runtime is outside the search path and expect exit 3. Keep the executable directory private to this experiment.

**Next step.** Phase E should begin with the original mod’s shipped DLL, an exact game and SKSE version pair, and an unchanged nested Papyrus call. Collect the baseline log, return value and save/load result before introducing an extension.
