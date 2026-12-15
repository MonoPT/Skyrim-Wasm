# Standalone development

Use this path to change and test developer tools without Skyrim. It does not build an SKSE plugin. Keep game files outside the checkout.

## Prerequisites

- Windows x64 with the Visual Studio C++ x64 tools, or x86-64 Linux with GCC/G++ and standard build tools. On Windows, the build recipe selects Windows x64 and MSVC explicitly, including when launched from Git Bash. A Visual Studio developer shell is not required.
- Git, just (tested 1.59.0), Xmake 3.0+ (tested 3.0.1), [uv](https://docs.astral.sh/uv/getting-started/installation/) and rustfmt (tested with Rust 1.88). Python and pip do not need to be on PATH.
- PowerShell 7 or the repository launcher. Windows bootstrap uses Windows PowerShell 5.1 and requires local scripts to be allowed. Linux bootstrap uses sh, curl, tar, gzip, GNU coreutils and [PowerShell runtime dependencies](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-linux). The launchers verify the pinned archive before installation.

Run at the repository root.

```sh
just doctor
just setup
just check
```

Doctor reports tools on PATH and the uv version. The build is the compiler and linker check. Setup recreates `.tools/dev` with Python 3.12 and installs the pinned wheels using uv. If uv cannot find a suitable Python, it can download one into its user-local managed Python directory. You do not need to activate the environment. Setup also verifies the C API and WABT downloads. Other development recipes initialize dependencies on first use and replace environments created by the old pip bootstrap.

If setup fails, read the first tool error. A checksum mismatch requires checking the source and cached archive before replacing anything. Never accept a new digest solely because a download changed.

The [Python lock](../../tools/requirements.txt) pins wheels for both platforms. [Native hashes](../research/phase-d/artifacts.sha256) select Wasmtime C API 48.0.11. The Python experiments use wasmtime 48.0.0. The [installer](../../tools/dependencies.py) verifies WABT 1.0.39 for wasm-objdump. Keep the two runtime versions distinct in reports. Build products, the environment and downloads stay in ignored directories. No global installation is required for these dependencies.

## Everyday workflow

| Change | Fast check |
| --- | --- |
| Reader, compiler, selection or cache | `just test-papyrus` |
| Native runtime | `just test-wasm` |
| Generated code or arithmetic semantics | `just test-compatibility` |
| All three and the developer tool regressions | `just test` |
| Before review | `just fmt`, then `just check` |

The formatter covers the justfile, Python tools and tests, native replay CLI, reusable guest call and the two existing Rust examples. The check also runs Ruff, clang-tidy and Git whitespace checks. The [CI definition](../../.github/workflows/standalone.yml) runs the default suite on Windows and Linux. It has no deployment step. Benchmark timings are excluded from pass criteria.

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

Run `just cross` with Zig 0.14.1 on Linux to produce build/windows/replay.exe and wasmtime.dll. Keep them together. This builds the test runner with the GNU Windows ABI. It cannot replace the MSVC toolchain needed to validate a real plugin.

For `just compile-papyrus`, set CAPRICA to the absolute path of [Caprica 0.3.0](https://github.com/Orvid/Caprica/releases/tag/v0.3.0/). Use Wine on Linux, optionally setting WINE to a launcher path. See the [tested binary digest and Wine requirements](../research/phase-e/README.md#reproduce-the-cloud-run). Each run writes six files to a fresh `build/caprica/` subdirectory: `Probe.pex`, `Negate.pex`, `ValueBase.pex`, `ValueChild.pex`, `PhaseEControl.pex` and `PhaseECaller.pex`. The recipe checks the instructions in all six files, including the Phase E call targets and how the callers use their results. The recipe prints the output directory so you can inspect `PhaseECaller.pex` with `just inspect-pex`. No files are installed in Skyrim.

## Comparing an actual VM trace

Run `just test-compatibility` to create build/fixtures/trace-input.json. Use the calls from that file when recording an unchanged OpenPapyrus execution. Capture the effective Probe.pex alongside the JSON report. Recompute pex_sha256 from that file, which may have different compiler metadata. The decoded functions must match the pinned fixture. Record the actual runtime and source revision and preserve every observed error, effect and completion. No game-side recorder exists yet.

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

1. Generate `build/fixtures/trace-input.json` with `just test-compatibility`.
   Use its Sum and Affine cases for the existing R22 comparison.
2. On the game machine, record the Skyrim and SKSE versions, OpenPapyrus AE
   1.1.0 build identity, and SHA-256 of the effective OpenPapyrus DLL. Capture the
   winning Probe.pex from the same profile and hash that copy.
3. Record each input, integer result, observed errors and effects, and VM
   completion count. Keep the report with Probe.pex. Record a deferred request
   separately from an actual execution if capturing native calls later.
4. Compare the report and supplied DLL using the command above. Keep the raw
   capture outside the generated fixtures directory. The separate Negate
   fixture has standalone coverage and can be observed independently in game.

## Distribution

The user deferred mod packaging and MO2 deployment until a real plugin exists. The dist recipe fails before building or copying anything. The standalone runner is never a release package.

## Experimental SKSE loader

On Linux with Zig on PATH, run `xmake build windows-plugin`. The output is
`build/windows/Skyrim-Wasm.dll`. On Windows, run `just build` to configure the
project for MSVC x64, then run `xmake build skyrim-wasm-plugin`. The output is
`build/bin/Skyrim-Wasm.dll`.

The loader targets Steam Skyrim 1.6.1170 and SKSE 2.2.6. At SKSE PostLoad it
reports OpenPapyrus.dll presence through Windows debugger output. Presence
alone does not verify the binary. D10 requires the shipped OpenPapyrus AE
1.1.0 DLL and its matching PDB to derive and verify the hook target. The
selector tests use supplied metadata and run through `xmake test`.

The loader and metadata checks use the
[SKSE 2.2.6 plugin interface](https://github.com/ianpatt/skse64/blob/9398d04592a7eb9d754f2997701116df1022f1b4/skse64/PluginAPI.h).

On Linux, build the mock SKSE harness with `xmake build windows-loader-test`.
Run `wine build/windows/skse-loader-test.exe build/windows/Skyrim-Wasm.dll`.
On Windows, build `xmake build skse-loader-test` and pass the built DLL path
to `build/bin/skse-loader-test.exe`. The harness loads the actual DLL, checks
the exports and calls the loader and PostLoad callback with a mock SKSE interface.
