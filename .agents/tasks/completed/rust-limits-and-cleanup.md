# Phase 2: Unbounded slice-based compiler FFI and higher IR limits

- Created 2026-12-30 on `rust-port`.
- Completed 2026-12-30 on `rust-port`.
- Proposal: `docs/proposals/rust-parity-and-performance.md` (Section 3).
- Goal: Replace fixed-size `RustProgramV2..V6` / `RustTextV4` / `RustOutputV2` / `RustCallPolicyV7` structs with a slice-based C ABI (`skyrim_compile_program_v8` + `skyrim_compile_buffer_free_v8`), raise IR limits (`MAX_INSTRUCTIONS = 16384`, `MAX_SLOTS = 2048`, `TEXT_LIMIT = 28672`), add 2-level chunked Wasm `br_table` dispatch for functions > 256 instructions, compute resumable `data_base` dynamically, and raise the 256-slot cap in `src/plugin/skse_entry.cpp`.

## Work

- [x] Raise IR limits (`MAX_INSTRUCTIONS = 16384`, `MAX_SLOTS = 2048`, `TEXT_LIMIT = 28672`) and combined static frame + literal limit (`STATIC_DATA_LIMIT = 32768`) in `crates/papyrus-ir/src/lib.rs`
- [x] Add 2-level chunked `br_table` dispatch (`CHUNK_SIZE = 128`) and dynamic `resumable_data_base` in `crates/papyrus-wasm`
- [x] Replace fixed-size V2–V7 compiler FFI with slice-based V8 ABI (`RustProgramV8`, `RustStepV8`, `RustOperandV8`, `RustCompileBuffer`, `skyrim_compile_program_v8`, `skyrim_compile_buffer_free_v8`) in `crates/skyrim-ffi/src/program.rs` and `src/runtime/rust_bridge.h`
- [x] Update `src/runtime/pex_translator.cpp` and `src/plugin/skse_entry.cpp` (`total_entries <= 2048`) to use V8 slices
- [x] Update `tests/rust_bridge.cpp`, `tests/rust_runtime.cpp`, and add large-program tests in `crates/wasm-runtime/tests/host_execution.rs` and `tests/translator.cpp`
- [x] Update `docs/compatibility/opcodes.md` and `docs/proposals/rust-parity-and-performance.md`
- [x] Verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, and `rust-validation-plugin`

## Verification

- `just fmt`: clean
- `just check`: all format/lint checks (`clang-format`, `rustfmt`, `ruff`, `clang-tidy`), 24 Rust tests (including 1,500-step chunked validation and 500-slot/350-step resumable execution), all 6 C++ Xmake tests (including 400-slot / 5,000-step / >32 KiB output and 320-slot / 345-step packed loop), 2,326 native comparisons, and 51 Python tests passed
- `just dist`, `xmake build skse-loader-test rust-validation-plugin`, and `skse-loader-test.exe dist\SKSE\Plugins\Skyrim-Wasm.dll`: passed
- Not yet tested in-game with Skyrim SE / OpenPapyrus 1.1.4.0

## Breaking changes (pre-release)

- Removed fixed-size compiler FFI V2–V7 (`RustProgramV2/V5/V6`, `RustTextV4`, `RustOutputV2`, `RustCallPolicyV7`, `skyrim_compile_program_v2..v6`, `skyrim_compile_resumable_v7`) in favor of `skyrim_compile_program_v8` and `skyrim_compile_buffer_free_v8`. All in-repo callers and tests were updated in the same change.
