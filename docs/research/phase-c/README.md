# Phase C · Host API and mod development

14 December 2026 · [Proposal](../../proposals/README.md) · [Runtime](../phase-a/README.md) · [PEX translation](../phase-b/README.md)

**Start with a small core WebAssembly interface and a Rust example.** WAT, Rust, C++ and AssemblyScript ran the same read, deferred request, event and restart sequence. A separate C# console module called one import. All results are from standalone Linux programs. No plugin, public SDK, package format or save behavior has been introduced.

## R11 · What should cross the guest boundary?

[Contract](contract.json) · [Host](host.py) · [Tests](verify.py)

Keep the PEX compiler's private operations separate from the public author API. A translated function needs VM frame and error semantics. An author querying a property needs a typed handle, a result and a lifetime guarantee. Both can call the same host service.

The probe uses signed i32 values throughout. The host owns a fixed snapshot with handles 1 through 256 and values equal to the handles. Zero is invalid. The test namespace is `probe_v1`.

| Operation | Measured or tested behavior |
| --- | --- |
| read(handle) | Returns a property or −1 for an invalid handle. |
| sum_range(first, count) | Returns one aggregate over consecutive values. Both guest paths sum the first N values, including N = 0. |
| defer(handle) | Returns a positive ticket. The simulator completes the read after the guest returns. |
| subscribe(event) | Accepts event 7 once per ticket. Delivery passes value 2. |
| resume(saved, value) | Guest adds the delivered value to explicit saved state. |

Two outstanding tickets fill the queue. A third returns −2. An invalid event or handle returns −1. A wrong generation, key, kind or missing ticket cannot consume a live request. The host removes a matched ticket before reentering the guest. The fixture resets fuel to one million per call and limits guest memory to 4 MiB. Those limits were chosen for testing. Native work also needs independent limits.

**Restart test.** Each guest queued a read of handle 2. The harness wrote schema, stage, guest SHA-256, generation, handle and saved value 40 to JSON. A new process rebuilt the store, incremented the generation, issued a fresh read and returned 42. A changed digest, stage, schema or invalid handle failed. This tests a repeatable read. Reissuing an inventory change could apply it twice. Require a recorded outcome or an operation-specific recovery decision for such effects. Never persist raw pointers, tickets, native stacks or live Wasmtime stores.

For the first game test, resolve one form through VM-owned handles, queue work to the owning thread, revalidate on delivery and return through the VM. Include module identity, generation and request ID on every completion. Then test a known Papyrus function, timer cancellation, event delivery and save during a pending read. These remain unverified. A mutable world may yield different results on replay.

### Native callback cost

[Harness](benchmark.cpp) · [First run](first.csv) · [Repeat](repeat.csv) · [Summary](summarize.py)

Median nanoseconds per guest invocation, scalar / batch. Each cell shows the first run followed by the repeat. Both paths include entry, return and result checks.

| Guest | 1 value | 4 values | 16 values | 256 values |
| --- | --- | --- | --- | --- |
| WAT | 444/411 · 800/1081 | 748/411 · 1094/729 | 1552/382 · 2784/319 | 17097/392 · 36696/392 |
| Rust | 460/480 · 445/601 | 875/535 · 580/322 | 1746/316 · 1725/303 | 24671/397 · 20860/399 |
| C++ | 448/445 · 462/507 | 830/487 · 567/360 | 1785/528 · 1274/319 | 30625/400 · 20401/393 |
| AssemblyScript | 579/588 · 363/380 | 756/498 · 544/376 | 1419/327 · 1285/352 | 25397/395 · 17522/393 |

The batch path made one callback and summed the same array in C++. The scalar path made N callbacks and added the values in the guest. Both returned N × (N + 1) / 2. At one value the winner varied. At 4, 16, 64 and 256 the batch median was lower in every comparison. At 256 the range was 0.39–0.40 µs batched versus 17.1–36.7 µs scalar.

Use bounded aggregate operations for repeated reads where one snapshot is semantically correct. Preserve order when individual calls can raise errors, observe mutations or cause side effects. These timings include different loop locations and fuel costs. They do not predict frame time, array transfer cost or a language ranking.

Linux x86-64, Xeon Platinum 8573C, GCC 14.2, Wasmtime C API 48.0.11 with fuel. Each process used one engine and a fresh store per guest. Each size used one discarded warmup pair and 11 alternating pairs of timed loops, with floor(20000 / (N + 1)) invocations per loop. Compilation and instantiation were outside the timer. The CSVs include 64 values and callback counts. Shared machine scheduling was uncontrolled.

## R12 · Language bindings

[Generator](bindings.py) · [Guests](guests/) · [Managed example](managed/) · [Managed test](managed_test.py)

| Guest | Bytes | Result |
| --- | ---: | --- |
| WAT | 359 | Handwritten reference |
| Rust | 383 | Generated imports, no standard library, abort on panic |
| C++ | 323 | Generated declarations, freestanding, no standard library |
| AssemblyScript | 289 | Generated imports, stub runtime, integer operations only |
| C# | 3,468,977 | Separate WASI console process model, one custom import among 29 imports |

The generator takes names and argument lists from JSON. The host checks both directions against actual module signatures before instantiation. Export bodies remain handwritten. No allocation, string encoding, exception transfer or managed object lifetime was tested. Add these cases before publishing language support. Keep the handwritten WAT as an independent reference. Evaluate WIT and Component Model bindings after the game paths work, including a suspend and resume test per compiler.

**C# findings.** The .NET 9.0.203 workload installed but its build target explicitly rejected WASI. With .NET 8.0.406, the ordinary native file reference did not expose the custom import in this experiment. The experimental internal MSBuild item `_WasmNativeFileForLinking` included a C shim for P/Invoke. The initial template build was 3,469,489 bytes. The table uses the clean rebuild from the included project. The console entry point called sum_range(1, 16) once and exited successfully after receiving 136. The test supplied WASI without inherited environment or preopened directories. The core guest loader rejects these extra imports. This experiment provides no evidence for a reusable C# instance or event callbacks. Avoid a dependency on private SDK settings in the public API.

## R14 · OpenPapyrus extension boundary

[Pinned source map](../upstream/README.md) · [Linux shared library](extension.cpp) · [Registration test](verify.py)

- OpenPapyrus [main.cpp](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/main.cpp#L5-L60) registers an SKSE listener and Papyrus bindings. The listed post-load and game transition cases currently break without negotiating an extension.
- SKSE [PluginAPI.h](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/PluginAPI.h#L172-L223) advises waiting for plugin loading to finish before establishing cross-plugin communication. Register for SKSE messages during load. Test provider registration at post-load and consumer discovery at post-post-load.
- [VirtualMachine.cpp](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2471-L2539) pushes a frame, calls the function and handles completion. Inspect this path for explicitly selected calls. Compare SetWaitingForLatent (2241), ReturnFromLatent (1421) and SaveGame/LoadGame (1863–1903) before attempting suspension.

The Linux library copied a versioned, size-checked callback table from Python. It rejected early use, wrong version, short table and duplicate registration. For each real guest the library requested handle 2 and completed it through the host. A stale generation and a duplicate completion failed. The host cleared pending work before detach. Subsequent requests and completions failed. This is a single-threaded test with the provider kept alive. Concurrent teardown, exceptions across callbacks, Windows calling conventions and DLL unload remain untested.

**Recommended upstream sequence**

1. With the hook on the verified original DLL, trace one selected nested call and compare return value, frame ownership, errors and scheduling with the unchanged VM. Leave unrelated calls untouched. Never rerun a partially executed function after a trap.
2. Propose a small optional execution interface upstream with a version, size, opaque IDs, explicit completion states and lifecycle notifications. Keep frame creation, latent transitions and save ordering inside OpenPapyrus. Keep Wasmtime, bindings and package resolution in a separate consumer. No C++ containers or allocator ownership cross the DLL boundary.
3. Test missing and incompatible consumers, new game, failed load and revert. Stop intake, invalidate generations, cancel queued work and drain active callbacks before releasing provider memory. Validate the handshake with two SKSE DLLs before relying on it. No upstream change or acceptance is assumed.

## R17 · Diagnosing traps

[Source lookup and negative digest test](diagnostics.py)

All four release guests trapped on purpose at function index 9. Record the module digest, guest identity, export, trap kind, function index, module offset, generation and ticket when available. Rate-limit repeated messages and omit player data and machine paths. The test prints the digest, trap code, index and offset. Preserve those fields even when symbols are unavailable.

The C++ debug build contained DWARF. Wasmtime's byte offset 321 minus the code section payload start 193 gave 128. LLVM resolved this to `probe.cpp` line 40, the intentional trap. A mismatched digest was refused.

**A matching binary hash alone cannot guarantee correct line information.** Adding AssemblyScript's npm bin directory to PATH caused Clang to invoke Binaryen wasm-opt 123 after linking at -O2. The 1,981-byte debug build trapped at 285. Subtracting 182 yielded 103, which LLVM mapped to line 28, a different function. The source assertion failed as intended. Clang's `-###` output confirmed the extra step. With asc selected by absolute path and no wasm-opt on PATH, the 2,140-byte debug build passed. Keep a known trap in the build checks. Treat unverified source lines as unreliable. PEX diagnostics will also need a compiler-generated map from final offsets to script, state, function and instruction.

## R18 · Local packages and versions

[Offline package experiment](packages.py)

The test stages two directories under a temporary `Data/SkyrimWasm/<id>/`. Each contains `main.wasm` and `manifest.json`. The manifest identifies a lowercase ID, package version, ABI namespace, SHA-256, requested imports and exact dependency versions. The contract fixes entry points. The host supplies grants separately. The test validates bytes and signatures before computing dependency order. It does not execute package initializers.

Both discovery orders resolved base before addon. Eleven rejection cases covered duplicate IDs, missing dependencies, version conflict, cycle, missing grants, invalid ID, stale ABI, digest mismatch, unknown capability, undeclared imports and incorrect signature.

Start with local files and exact versions. Keep package version, host ABI and save schema independent. Resolve the whole graph before activation and report the failing dependency. A digest supplied by the same package detects inconsistency but cannot authenticate its author. The fixture assumes trusted directories and well-formed JSON. Before loading external packages, test size limits, malformed metadata, symlinks, Windows case collisions, mod manager overlays and replacement between validation and execution. Retain the validated bytes for instantiation. Do not fetch dependencies automatically.

## Reproduction on Linux

Run from this directory. Use Python with wasmtime 48.0.0, Rust 1.88.0 with wasm32-unknown-unknown, AssemblyScript 0.28.8, WASI SDK 25 and the Wasmtime 48.0.11 C API. Use a fresh output directory. Leave wasm-opt off PATH for the source test. Keep Python and C++ assertions enabled.

```sh
export WASI_SDK_PATH=/absolute/path/to/wasi-sdk-25
export WASMTIME_ROOT=/absolute/path/to/wasmtime-c-api
export ASC=/absolute/path/to/node_modules/.bin/asc
out=/tmp/skyrim-phase-c

sh build.sh "$out"
g++ -std=c++20 -Wall -Wextra -fPIC -shared extension.cpp -o "$out/extension.so"

python3 -B verify.py "$out"
python3 -B diagnostics.py "$out"
python3 -B packages.py "$out"

g++ -std=c++20 -Wall -Wextra -O2 -g benchmark.cpp \
    -I"$WASMTIME_ROOT/include" -L"$WASMTIME_ROOT/lib" \
    -Wl,-rpath,"$WASMTIME_ROOT/lib" -lwasmtime -o "$out/benchmark"

"$out/benchmark" "$out" > "$out/first.csv"
"$out/benchmark" "$out" > "$out/repeat.csv"
python3 summarize.py "$out/first.csv" "$out/repeat.csv"
```

For the separate C# experiment select SDK 8.0.406 with wasi-experimental 8.0.13 and WASI SDK 24. The research project uses a private build item that can change between SDK releases.

```sh
export WASI_SDK_PATH=/absolute/path/to/wasi-sdk-24
cp -R managed "$out/managed"
dotnet publish "$out/managed/Probe.csproj" -c Release
python3 -B managed_test.py "$(find "$out/managed/bin" -name Probe.wasm | head -1)"
```

## Next research

Phase D can test Xmake and Windows dependencies, compare runtimes, review licensing and reuse, and design CI. Start by reproducing the native benchmark and diagnostic checks in a pinned toolchain. Phase E requires Skyrim for VM behavior, real handles, plugin interactions, saves and frame times.
