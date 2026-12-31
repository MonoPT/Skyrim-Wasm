# Skyrim-Wasm

Build and test standalone Papyrus-to-WebAssembly experiments on x64 Linux or Windows. The experimental Windows SKSE plugin uses the [pinned OpenPapyrus 1.1.4 fork](docs/development/setup.md#experimental-skse-loader) with a Rust-only Papyrus-to-Wasm compiler (`papyrus-wasm` / `skyrim-ffi`) and a Rust-owned Wasmtime 48.0.11 runtime (`wasm-runtime`) statically linked into `Skyrim-Wasm.dll` (no separate `wasmtime.dll`). C++ is limited to SKSE, CommonLibSSE-NG, OpenPapyrus hooks, and the thin FFI/packed-stream decoder bridge. Functions that hit a VM-suspending call use [single-stack OSR deoptimization](docs/architecture/decisions/0002-osr-deoptimization.md) to materialize live locals onto the native `BSScript::Stack` and hand off to OpenPapyrus with save-agnostic `.ess` compatibility. See the [Batch 2.5 Rust validation report](docs/compatibility/rust-port-validation-2026-12-30.md) for live AE 1.6.1170 + OpenPapyrus 1.1.4.0 findings and the [heavy-modlist test](docs/compatibility/heavy-modlist-2026-12-18.md) for an earlier build.

Read the [alignment audit](docs/development/alignment-audit.md) before testing in-game. A guest initialization failure can leave selection rules unapplied.

## Quick start

Install Git, [just](https://just.systems/), [Xmake](https://xmake.io/) 3.0+, [uv](https://docs.astral.sh/uv/), a C++20 compiler and Rust 1.95+ with Cargo and rustfmt. On Windows, install the Visual Studio C++ x64 tools; Xmake locates them at build time. Setup uses uv to create a Python 3.12 virtual environment. The launcher uses PowerShell 7 or downloads a verified local copy.

```sh
just doctor
just setup
just check
just inspect-pex build/fixtures/Probe.pex
just inspect-wasm build/fixtures/Sum.wasm
```

## Developer commands

| Command | Purpose |
| --- | --- |
| `just` | List recipes. |
| `just doctor` / `just setup` | Check prerequisites and install dependencies, including the uv virtual environment. |
| `just build` | Build the standalone runner and selector checks in build/bin. |
| `just cross` | Build the Windows runner from Linux with Zig. |
| `just check` / `just fmt` | Check formatting, static analysis and tests, or apply formatting. |
| `just test` | Run all standalone tests. |
| `just test-papyrus` / `just test-wasm` | Run the Papyrus or runtime checks. |
| `just test-compatibility` | Compare native WASM execution with the reference interpreter. |
| `just compare-trace FILE` | Compare a captured VM trace with both standalone paths. |
| `just prepare-rust-probe` | Prepare the [deferred probe](docs/development/rust-probe.md) locally on Windows with Caprica. No deployment. |
| `just prepare-rust-validation` | Build the [isolated comparison kit](docs/development/rust-probe.md) for the D09 manual quest on Windows. |
| `just compile-papyrus` | Compile seven standalone Papyrus fixtures with Caprica. |
| `just inspect-pex FILE` / `just inspect-wasm FILE` | Inspect a Skyrim PEX file or disassemble a WASM module. |
| `just benchmark` | Measure calls to the sample loop. |
| `just dist` | Build and stage `dist/SKSE/Plugins/Skyrim-Wasm.dll` on Windows. |
| `just deploy` | Build, stage, and copy `dist/SKSE/Plugins/*` to `SKYRIM_WASM_MO2_MOD` on Windows. |

See the [experimental loader build instructions](docs/development/setup.md#experimental-skse-loader) for Windows and the current Linux cross-build limitation.

[Setup and troubleshooting](docs/development/setup.md) · [Compatibility](docs/compatibility/opcodes.md) · [OSR architecture decision](docs/architecture/decisions/0002-osr-deoptimization.md) · [Heavy-modlist report](docs/compatibility/heavy-modlist-2026-12-18.md) · [WIT contract](wit/README.md) · [Rust guest example](guests/rust-example/README.md) · [Research](docs/research/README.md)

## License

Skyrim-Wasm uses the [GNU General Public License, version 3](LICENSE).

The Rust workspace (`papyrus-ir`, `papyrus-pex`, `papyrus-wasm`, `wasm-runtime`, `skyrim-ffi`) compiles and executes Papyrus functions using Int, Float, Bool, String, Object, None and arrays of those types. It supports arithmetic, wrapping signed comparisons, branches, scalar/string/object/array members, self getters, property reads/writes, synchronous native calls and resumable/OSR suspension. Run `cargo test --workspace --locked` without Skyrim. See [supported instructions](docs/compatibility/opcodes.md) and the [port plan](docs/proposals/shared-rust.md).
