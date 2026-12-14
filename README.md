# Skyrim-Wasm

Build and test standalone Papyrus-to-WebAssembly experiments on x64 Linux or Windows. There is no playable Skyrim plugin yet.

## Quick start

Install Git, [just](https://just.systems/), [Xmake](https://xmake.io/) 3.0+, Python 3.11+ with pip and venv, a C++20 compiler and rustfmt. Use a Visual Studio x64 developer shell on Windows. The launcher uses PowerShell 7 or downloads a verified local copy.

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
| `just doctor` / `just setup` | Check prerequisites and install local dependencies. |
| `just build` | Build the standalone runner in build/bin. |
| `just cross` | Build the Windows runner from Linux with Zig. |
| `just check` / `just fmt` | Check formatting, static analysis and tests, or apply formatting. |
| `just test` | Run all standalone tests. |
| `just test-papyrus` / `just test-wasm` | Run the Papyrus or runtime checks. |
| `just test-compatibility` | Compare native WASM execution with the reference interpreter. |
| `just compare-trace FILE` | Compare a captured VM trace with both standalone paths. |
| `just compile-papyrus` | Compile the example scripts with Caprica. |
| `just inspect-pex FILE` / `just inspect-wasm FILE` | Inspect a Skyrim PEX file or disassemble a WASM module. |
| `just benchmark` | Measure calls to the sample loop. |
| `just dist` | Unavailable until a real plugin exists. |

[Setup and troubleshooting](docs/development/setup.md) · [Compatibility](docs/compatibility/opcodes.md) · [Research](docs/research/README.md)

## License

Skyrim-Wasm uses the [GNU General Public License, version 3](LICENSE).
