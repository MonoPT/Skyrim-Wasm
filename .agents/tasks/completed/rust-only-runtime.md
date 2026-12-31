# Rust-only compiler and Wasmtime runtime for Skyrim-Wasm

- Created 2026-12-30 on `rust-port`.
- Completed 2026-12-30 on `rust-port`.
- Goal: Remove the duplicate C++ Papyrus-to-Wasm translator and C++ Wasmtime C-API runtime so the Skyrim SKSE plugin uses Rust for both compilation (`papyrus-wasm` / `skyrim-ffi`) and Wasmtime execution (`wasm-runtime`), keeping C++ strictly for SKSE, CommonLibSSE-NG, OpenPapyrus hooks/VM interop, and thin FFI/packed-stream decoding.
- Preserved Papyrus semantics, VM ownership, thread affinity, OpenPapyrus 1.1.4.0 ABI safety checks, and standalone offline test coverage (`just check`, `cargo test --workspace --locked`).
- Excluded Mudcrab integration and Batch 3.

## Work

- [x] Finish Batch 2.5 in-game validation baseline (`completed/SR25-windows-skyrim.md`)
- [x] Expand `crates/wasm-runtime` (`src/host.rs`, `src/host/callbacks.rs`) and `crates/skyrim-ffi` (`src/host_runtime.rs`) to own Wasmtime engines, stores, fuel budgets, guest string heap, resumable snapshots, and the full 45-callback host ABI
- [x] Fix Rust compiler `SlotType::None` local slots (`::nonevar`), void returns, and wrapping 32-bit signed integer comparisons (`papyrus-ir`, `papyrus-wasm`, `papyrus-pex`, `skyrim-ffi`)
- [x] Replace `src/runtime/guest_call.cpp` Wasmtime C-API runtime and `tools/replay.cpp` `<wasmtime.h>` usage with thin Rust FFI wrappers; remove `wasmtime.dll` delay-load linkage and `LoadLibraryW(wasmtime.dll)` from `src/plugin/skse_entry.cpp` and `xmake.lua`
- [x] Remove C++ bytecode codegen (`TranslatePackedFunction`, `TranslateLatentFunction`, `TranslateResumableFunction`) from `src/runtime/pex_translator.cpp`, keeping only OpenPapyrus packed-stream decoding, `TryDecodeConstReturn`, and Rust FFI marshaling
- [x] Fix `arr->empty()` to `arr->size() == 0` in `G08ArrayFindCallback` and `G08ArrayFindStrCallback` in `src/plugin/skse_entry.cpp`
- [x] Update standalone tests, `xmake.lua`, `scripts/recipes.ps1`, `tools/dependencies.py`, `.github/workflows/standalone.yml`, `README.md`, and `docs/`

## Decisions and handoff

- 2026-12-30: User requested Rust-only Wasm (no maintained C++ translator/runtime; C++ only where needed for SKSE and CommonLib) and instructed "Commit and remove the c++" after Batch 2.5 validation completed.
- 2026-12-30: Changed 5 `HostCallbacks` parameters (`call_native_static`, `call_native_method`, `call_native_static_str`, `call_native_method_str`, `suspend_call`) from `std::span<const NativeArg>` to `(const NativeArg *, size_t)` and made `ScalarKind : uint32_t` so `PreparedGuest::HostCallbacks` is layout-identical to Rust `#[repr(C)] RawHostCallbacks` (`static_assert` verified on both sides).
- 2026-12-30: Added a `before_build` mtime check in `xmake.lua`'s `use_rust_runtime()` so C++ executables and `Skyrim-Wasm.dll` automatically relink whenever `skyrim_ffi` rebuilds.

## Verification

- `just fmt` passed.
- `just check` passed on Windows x64:
  - `cargo fmt`, `rustfmt`, `just --fmt`, `git diff --check`, `ruff format`, `ruff check`, `clang-format`, `clang-tidy`.
  - `cargo test --workspace --locked` (including 5 new `crates/wasm-runtime/tests/host_execution.rs` tests and 5 existing `lifecycle.rs` tests).
  - All 6 Xmake test suites (`replay`, `translator-tests`, `selection-tests`, `concurrency-tests`, `rust-bridge-tests`, `rust-runtime-tests`), Phase B checks, Phase A isolation, 2,326 native comparisons, and 50/50 Python unit tests.
- `just dist` built and staged `dist/SKSE/Plugins/Skyrim-Wasm.dll` (12.5 MB, statically linking Rust compiler + Wasmtime 48.0.11; verified `wasmtime.dll` does not appear in the binary or `dist/SKSE/Plugins/`) and `skyrim-wasm-guest.wasm`.
- `xmake build skse-loader-test` + `.\build\bin\skse-loader-test.exe .\dist\SKSE\Plugins\Skyrim-Wasm.dll` passed.
- `xmake build rust-validation-plugin` compiled and linked cleanly.
- Untested on this machine: Linux `just check` / `just cross` (Zig + `x86_64-pc-windows-gnu` cross-build) and live in-game Skyrim run with the new statically linked Rust-only `Skyrim-Wasm.dll`.
