# Skyrim-Wasm WIT Contract

Single-source-of-truth [WebAssembly Interface Types (WIT)](https://component-model.bytecodealliance.org/design/wit.html) definition for Skyrim-Wasm guest modules (`skyrim:wasm@0.1.0`).

## Layout

- `world.wit`: Defines `types`, `diagnostics`, `tasks`, `game`, and the `guest` world (`run(arg: s32) -> s32`).

## Target guest generators

Once Component Model hosting is enabled in `Skyrim-Wasm`:
- **Rust:** `wit-bindgen`
- **Go (TinyGo):** `wit-bindgen-go`
- **TypeScript / JavaScript:** `jco` (`ComponentizeJS`)

## Current runtime status

`Skyrim-Wasm.dll` currently executes core WASM modules (`guests/rust-example/`) via Wasmtime's C API using `env.host_native_read` and `env.host_wait_ms`. This `wit/` package defines the target multi-language contract as we expand from core stubs to real Skyrim game-state bindings.
