# Standalone development

Use this path to change and test developer tools without Skyrim. It does not build an SKSE plugin. Keep game files outside the checkout.

## Prerequisites

- Windows x64 with the Visual Studio C++ x64 tools, or x86-64 Linux with GCC/G++ and standard build tools. On Windows, the build recipe selects Windows x64 and MSVC explicitly, including when launched from Git Bash. A Visual Studio developer shell is not required.
- Git, just (tested 1.59.0), Xmake 3.0+ (tested 3.0.1), [uv](https://docs.astral.sh/uv/getting-started/installation/) and Rust 1.95+ with Cargo and rustfmt. Python and pip do not need to be on PATH.
- PowerShell 7 or the repository launcher. Windows bootstrap uses Windows PowerShell 5.1 and requires local scripts to be allowed. Linux bootstrap uses sh, curl, tar, gzip, GNU coreutils and [PowerShell runtime dependencies](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-linux). The launchers verify the pinned archive before installation.

Run at the repository root.

```sh
just doctor
just setup
just check
```

Doctor reports tools on PATH and the uv version. The build is the compiler and linker check. Setup recreates `.tools/dev` with Python 3.12 and installs the pinned wheels using uv. If uv cannot find a suitable Python, it can download one into its user-local managed Python directory. You do not need to activate the environment. Setup also verifies the C API and WABT downloads. Other development recipes initialize dependencies on first use and replace environments created by the old pip bootstrap.

If setup fails, read the first tool error. A checksum mismatch requires checking the source and cached archive before replacing anything. Never accept a new digest solely because a download changed.

The [Python lock](../../tools/requirements.txt) pins wheels for both platforms. The Rust runtime (`crates/wasm-runtime`) statically links Wasmtime 48.0.11. The Python experiments use wasmtime 48.0.0. The [installer](../../tools/dependencies.py) verifies WABT 1.0.39 for wasm-objdump. Keep the two runtime versions distinct in reports. Build products, the environment and downloads stay in ignored directories. No global installation is required for these dependencies.

## Everyday workflow

| Change | Fast check |
| --- | --- |
| Reader, compiler, selection or cache | `just test-papyrus` |
| Native runtime | `just test-wasm` |
| Generated code or arithmetic semantics | `just test-compatibility` |
| All three and the developer tool regressions | `just test` |
| Before review | `just fmt`, then `just check` |

The formatter covers the justfile, Python tools and tests, native replay CLI, reusable guest call and the Rust workspace and examples. The check also runs Ruff, clang-tidy and Git whitespace checks. The [CI definition](../../.github/workflows/standalone.yml) runs the default suite on Windows and Linux. It has no deployment step. Benchmark timings are excluded from pass criteria.

`just test` and `just check` also exercise the native runner with a self-authored WAT fixture that returns 41 for input 0. They verify that a missing export, wrong result type, deliberate trap and fuel exhaustion fail without reporting a successful comparison. No game files are used.

```sh
just test-compatibility
just inspect-pex build/fixtures/Probe.pex
just inspect-wasm build/fixtures/Sum.wasm
just benchmark
```

The PEX inspector outputs JSON with declared types, parent, fields, states, properties, functions, calls and branch targets. Eligibility comes from the restricted translator. Files must be Skyrim 3.2 and at most 4 MiB. Expect unsupported text encodings and other formats to fail. The WASM inspector prints sections and disassembly, including imports and memory declarations where present. Neither command executes the inspected file.

The benchmark writes build/fixtures/timing.csv. It excludes compilation, discards a warmup and times eleven batches of 500 calls per size including Python entry and result checks. Use it for local comparisons only.

## Optional compilers

Run `just cross` with Zig 0.14.1 and the `x86_64-pc-windows-gnu` Rust target on Linux to produce `build/windows/replay.exe` and `build/windows/Skyrim-Wasm.dll` with Wasmtime statically linked. This builds with the GNU Windows ABI and cannot replace the MSVC toolchain needed to validate a real plugin.

For `just compile-papyrus`, set CAPRICA to the absolute path of [Caprica 0.3.0](https://github.com/Orvid/Caprica/releases/tag/v0.3.0/). Use Wine on Linux, optionally setting WINE to a launcher path. See the [tested binary digest and Wine requirements](../research/phase-e/README.md#reproduce-the-cloud-run). Each run writes seven files to a fresh `build/caprica/` subdirectory: `Probe.pex`, `Negate.pex`, `CompareInt.pex`, `ValueBase.pex`, `ValueChild.pex`, `PhaseEControl.pex` and `PhaseECaller.pex`. The recipe checks the instructions in all seven files, including the Phase E call targets and how the callers use their results. The recipe prints the output directory so you can inspect `PhaseECaller.pex` with `just inspect-pex`. No files are installed in Skyrim.

## Comparing an actual VM trace

Run `just test-compatibility` to create build/fixtures/trace-input.json. Use the calls from that file when recording an unchanged OpenPapyrus execution. Capture the effective Probe.pex alongside the JSON report. Recompute pex_sha256 from that file, which may have different compiler metadata. The decoded functions must match the pinned fixture. Record the actual runtime and source revision and preserve every observed error, effect and completion. The capture checklist below generates a game-side caller log.

This shortened example shows the schema. A complete report requires every input exactly once.

```json
{
    "runtime": "example-only",
    "revision": "example-only",
    "pex_sha256": "replace-with-actual-digest",
    "calls": [
        {
            "function": "Sum",
            "input": 10,
            "result": 45,
            "errors": [],
            "effects": [],
            "completions": 1
        }
    ]
}
```

Run `just compare-trace path/to/trace.json`. The comparator checks the report against the Phase B interpreter and executes the same vectors through the C API. A digest mismatch, missing case, duplicate, wrong output, unexpected error or effect, or invalid completion count fails the run. The tool cannot authenticate a trace's origin. Mark simulated inputs explicitly. Keep original failing reports outside build/fixtures, which is regenerated.

To compare a recorded DLL hash with the deployed binary, record the lowercase SHA-256
in `openpapyrus_sha256` and add `--openpapyrus-dll path/to/OpenPapyrus.dll` to
`python tools/lab.py trace path/to/trace.json`. Use the project virtual
environment and build the replay runner first. This check is optional for
existing reports and required when supplying the DLL.

### R22 capture checklist

1. Prepare the manifest against the same compiled Probe.pex that will run in the
   disposable game profile. Keep the generated driver, manifest, and effective
   PEX together. Use the project virtual environment.

   ```sh
   python tools/lab.py prepare path/to/Probe.pex
   python tools/record_trace.py generate build/fixtures/trace-input.json path/to/R22Capture.psc
   ```

2. Compile R22Capture.psc for Skyrim alongside the Probe source, with the
   game's Debug script available to the compiler for the Trace signature.
   Use the compiled R22Capture.pex and the exact Probe.pex hashed in step 1.
   Enable Papyrus logging and tracing in the disposable profile.
3. Call `R22Capture.RunBatch` with the zero-based batch number and a unique
   capture ID such as `r22-01`. The current manifest has batches 0 through
   36. Run each once using the same ID. Preserve the Papyrus log and record the
   runtime, OpenPapyrus revision, and the effective DLL. The console entry point
   and logging still need a live Skyrim check.
4. Extract the caller-observed returns into a report next to the effective
   Probe.pex. The tool rejects missing or duplicate ordinals and mismatched PEX
   digests.

   ```sh
   python tools/record_trace.py extract build/fixtures/trace-input.json Papyrus.0.log capture/trace.json --capture-id r22-01 --pex capture/Probe.pex --dll path/to/OpenPapyrus.dll --runtime "Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0" --revision d924221484483ff0c2b70174f8f067041fedc48a
   ```

5. Fill the three null fields on each case using separately observed VM
   evidence for errors, effects, and completion count. The caller log supplies
   integer returns. The comparator rejects unknown evidence. Compare the
   finished report against the same DLL using the command above.

## Distribution

On Windows, `just dist` builds the MSVC x64 plugin and clears `dist/`. Xmake installs `Skyrim-Wasm.dll` (with the Rust compiler and Wasmtime 48.0.11 statically linked; no `wasmtime.dll` is needed) into `dist/SKSE/Plugins/`. The recipe compiles [fixed_return.wat](../../tests/fixtures/fixed_return.wat) into `skyrim-wasm-guest.wasm`. Its exported function returns 41.

Set `SKYRIM_WASM_MO2_MOD` to the destination mod folder before running `just deploy`. The recipe rebuilds the package and overwrites matching files in the mod's `SKSE/Plugins/` directory. Keep OpenPapyrus installed as a separate mod. Install the [optional Rust guest](../../guests/rust-example/README.md) separately.

## Experimental SKSE loader

On Windows, run `just build` to configure MSVC x64, then `xmake build skyrim-wasm-plugin` to produce `build/bin/Skyrim-Wasm.dll`. Use `just dist` for a staged package.

Use Steam Skyrim 1.6.1170 and SKSE 2.2.6 with the [vendored OpenPapyrus fork](../../vendor/openpapyrus/) based on [1.1.4](https://github.com/Nightfallstorm/OpenPapyrus/tree/e191d51e2ed6d2160a7fa8cb6ce4c4cc09e1e953). The [earlier game results](../research/phase-e/README.md) do not validate this build. The fork supplies two latent wait exports. Install the matching DLL separately. Older DLLs and stock upstream builds fail the exact SHA-256 check before hook installation.

The [binary pin and addresses](../../src/plugin/openpapyrus_abi.h) belong to one linked DLL. A rebuild requires verifying the matching PDB, virtual table slots and hash together. Never update the digest alone. Eligible scalar functions can run through Wasmtime. Unsupported translations fall back to OpenPapyrus. A trap during translated execution aborts the selected call.

For the fork's separate CMake build, set `CLIB_PATH` in its local environment to [Nightfallstorm/CommonLibSSE at 42b03c38](https://github.com/Nightfallstorm/CommonLibSSE/tree/42b03c38a139de71b7a38f562cc416422e62ebe7) with submodules initialized. This revision provides `ObjectTypeInfo::LookupMemberVariableName` and 32-bit line numbers. Use the Windows clang-cl RelWithDebInfo flatrim preset with static-md fmt and spdlog. The Skyrim-Wasm Xmake target continues to use its own CommonLibSSE-NG package.

### Selection and known limitations

The plugin reads `Skyrim-Wasm.ini` beside the plugin DLL after preparing guests. General scalar translation defaults to enabled. Under `[General]`, `bEnabled=0` disables that path. Deny rules take precedence over allow rules. An empty allow list imposes no additional restriction.

**Check initialization before relying on these settings.** A guest load failure can prevent the plugin from reading the INI while leaving translation eligible. See the [audit](alignment-audit.md) for this risk and the integer comparison discrepancy.

### Loader checks

The loader and metadata checks use the
[SKSE 2.2.6 plugin interface](https://github.com/ianpatt/skse64/blob/9398d04592a7eb9d754f2997701116df1022f1b4/skse64/PluginAPI.h).

On Linux, `just cross` builds the Windows replay runner. The separate `windows-plugin` target omits runtime sources and Wasmtime dependencies. Expect that target and `windows-loader-test` to fail until the build rules are updated.

On Windows, build `xmake build skse-loader-test` and pass the built DLL path
to `build/bin/skse-loader-test.exe`. The harness loads the actual DLL, checks
the exports and calls the loader and PostLoad callback with a mock SKSE interface.

## Shared Rust compiler and runtime

Use Rust 2024 (Cargo and rustfmt, Rust 1.95 or newer). Run `cargo test --workspace --locked` from the root. The guest example retains its separate workspace. After normal setup, run `xmake test "translator-tests/*" "rust-bridge-tests/*" "rust-runtime-tests/*"` to verify the OpenPapyrus packed-stream decoder, Rust compiler, and Rust-owned Wasmtime runtime end-to-end.

See the [deferred Rust probe](rust-probe.md) for the standalone probe kit and log checker. Both the standard plugin (`skyrim-wasm-plugin`) and the probe/validation targets compile and execute exclusively through Rust (`skyrim-ffi` + `wasm-runtime`).

The [compiler interface](../../src/runtime/rust_bridge.h) uses the slice-based V8 ABI (`RustProgramV8` / `skyrim_compile_program_v8` + `skyrim_compile_buffer_free_v8`). C++ resolves packed jump addresses and passes up to 16,384 decoded instructions, 2,048 slots, and 28 KiB of static text literals (bounded jointly with the resumable frame below the 32 KiB string heap), producing up to 1 MiB of compiled Wasm. Functions larger than 256 instructions use 2-level chunked `br_table` dispatch (128 instructions per chunk). Mode `0` emits synchronous modules; mode `1` emits resumable modules with per-instruction `sync_flags` decisions supplied by `NativeCallFilter`. Unsupported bodies return `-1` and stay on OpenPapyrus.

The PEX reader follows the big-endian layout in [Mudcrab's parser](https://github.com/Mudcrab-Team/mudcrab/blob/f3811df10becf379a9f02a86bf6b30227cc00d7d/crates/converter/src/script.rs) under GPL-3.0-or-later. It accepts Skyrim 3.2 fixtures with Int, Float, Bool, String, Object, None and array slots. Run `cargo run --locked -p papyrus-pex --example compile_scalar -- input.pex > output.wasm` (or add `--resumable`) to emit a binary module to stdout.

Rust callers can use `compile_resumable_with(&program, |ip, target| ...)`. The selector receives a zero-based instruction index and a borrowed `CallTarget` with the original name bytes; returning `false` requests suspension. In `Skyrim-Wasm.dll`, resumable modules execute Step 0 synchronously inside `HookedScriptFunctionCall` and use [single-stack OSR deoptimization](../architecture/decisions/0002-osr-deoptimization.md): if Step 0 finishes (`status == 0`), the return value is written immediately; if it reaches a suspending call (`status == 1`), live Wasm locals are materialized back onto the native `RE::BSScript::StackFrame` (preserving declared `TypeInfo`), `instructionPointer` is set to `ResumablePlan::step_bit_offsets[suspend_ip]`, and execution continues in OpenPapyrus on the same single `BSScript::Stack`. Functions whose first instruction already suspends (`first_step_suspends == true`) bypass Wasm caching and run directly in OpenPapyrus.

The [resumable guest](../../crates/papyrus-wasm/src/program/resume.rs) exports `run(i32) -> i32` at frame address `1028`. The first three 32-bit words store `next_ip`, return bits, and destination slot; parameters and locals follow at offset `12`. Packed strings encode `(offset << 16) | len` (`0` for `""`). Standalone tests can still resume suspended snapshots directly via `PreparedGuest::invokeResumableStep`.

### Rust-owned runtime

Run `cargo test --locked -p wasm-runtime` for the [Rust host tests](../../crates/wasm-runtime/tests/host_execution.rs), [opcode conformance tests](../../crates/wasm-runtime/tests/opcode_conformance.rs), and [lifecycle tests](../../crates/wasm-runtime/tests/lifecycle.rs), and `xmake test "rust-runtime-tests/*"` for the [C++ session host](../../tests/rust_runtime.cpp). Both run under `just check`. The first build compiles Wasmtime 48.0.11 with Cranelift and requires Rust 1.95 or newer. Xmake builds `skyrim-ffi` with Cargo's `--release --features runtime` flag and links it statically into `replay`, all native test binaries, and `Skyrim-Wasm.dll`. No external `wasmtime.dll` or `libwasmtime.so` is required.

The `PreparedHost` runtime pre-instantiates compiled modules with Wasmtime's `InstancePre` and pooling allocator (`4 MiB` linear memory, `5,000,000` fuel budget per call, falling back to on-demand allocation if virtual-address reservation is constrained). Standalone lifecycle tests in `tests/rust_runtime.cpp` also exercise single-use wait tickets and `SW01` in-session fuel/memory snapshots across the [runtime ABI](../../src/runtime/rust_runtime.h); those snapshots are for standalone session tests only and do not alter SKSE `.ess` saves.
