# Standalone development

Use this path to change and test developer tools without Skyrim. It does not build an SKSE plugin. Keep game files outside the checkout.

## Prerequisites

- Windows x64 with Visual Studio C++ tools in a developer shell, or x86-64 Linux with GCC/G++ and standard build tools.
- Git, just (tested 1.59.0), Xmake 3.0+ (tested 3.0.1), Python 3.11+ with pip and venv, and rustfmt (tested with Rust 1.88). Use python on Windows or python3 on Linux. On Debian install the matching python3-venv package.
- PowerShell 7 or the repository launcher. Windows bootstrap uses Windows PowerShell 5.1 and requires local scripts to be allowed. Linux bootstrap uses sh, curl, tar, gzip, GNU coreutils and [PowerShell runtime dependencies](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-linux). The launchers verify the pinned archive before installation.

Run at the repository root.

```sh
just doctor
just setup
just check
```

Doctor reports tools on PATH and checks Python's minimum version. The build is the compiler and linker check. Setup creates a local virtual environment and verifies the C API and WABT downloads. Other development recipes initialize dependencies on first use. If setup fails, read the first tool error. A checksum mismatch requires checking the source and cached archive before replacing anything. Never accept a new digest solely because a download changed.

The [Python lock](../../tools/requirements.txt) pins wheels for both platforms. [Native hashes](../research/phase-d/artifacts.sha256) select Wasmtime C API 48.0.11. The Python experiments use wasmtime 48.0.0. The [installer](../../tools/dependencies.py) verifies WABT 1.0.39 for wasm-objdump. Keep the two runtime versions distinct in reports. Build products, the environment and downloads stay in ignored directories. No global installation is required for these dependencies.

## Everyday workflow

| Change | Fast check |
| --- | --- |
| Reader, compiler, selection or cache | `just test-papyrus` |
| Native runtime | `just test-wasm` |
| Generated code or arithmetic semantics | `just test-compatibility` |
| All three and the developer tool regressions | `just test` |
| Before review | `just fmt`, then `just check` |

The formatter covers the justfile, Python tools and tests, native runner and the two existing Rust examples. The check also runs Ruff, clang-tidy and Git whitespace checks. The [CI definition](../../.github/workflows/standalone.yml) runs the default suite on Windows and Linux. It has no deployment step. Benchmark timings are excluded from pass criteria.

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

For `just compile-papyrus`, set CAPRICA to the absolute path of [Caprica 0.3.0](https://github.com/Orvid/Caprica/releases/tag/v0.3.0/). Use Wine on Linux, optionally setting WINE to a launcher path. See the [tested binary digest and Wine requirements](../research/phase-e/README.md#reproduce-the-cloud-run). The command compiles Probe, ValueBase and ValueChild in a new build/caprica directory and checks the emitted instructions. It prints the directory for inspection. No files are installed in Skyrim.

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

## Distribution

The user deferred mod packaging and MO2 deployment until a real plugin exists. The dist recipe fails before building or copying anything. The standalone runner is never a release package.
