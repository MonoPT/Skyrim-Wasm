# SR01 · Call the Rust compiler from C++

Queued 2026-12-30. Superseded and completed 2026-12-30 on `rust-port`. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md) and [rust-parity-and-performance.md](../../../docs/proposals/rust-parity-and-performance.md).

## Completion summary

- Superseded by the Rust-only compiler and runtime transition (`dc6e4ae`, `0415473`, `1d16058`, `4dc427d`, `fdb19cd`, `7dbabb9`): the duplicate C++ Papyrus-to-Wasm translator and C-API Wasmtime wrapper were removed, the slice-based V8 FFI (`skyrim_compile_program_v8`) replaced bounded V2–V7 structs, and all 36 opcodes are verified in Rust, packed C++, and `.pex` tests.
- Historical notes from initial bridge bring-up (2026-12-30): V1 by-value ABI and Linux/Windows bridge tests passed before full migration to V8 and Rust-owned Wasmtime 48.0.11.
