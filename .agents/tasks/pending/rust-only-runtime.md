# Rust-only compiler and Wasmtime runtime for Skyrim-Wasm

- Created 2026-12-30 on rust-port (pending completion of Batch 2.5 in-game validation).
- Goal: Remove the duplicate C++ Papyrus-to-Wasm translator and C++ Wasmtime C-API runtime so the Skyrim SKSE plugin uses Rust for both compilation (`papyrus-wasm` / `skyrim-ffi`) and Wasmtime execution (`wasm-runtime`), keeping C++ strictly for SKSE, CommonLibSSE-NG, and OpenPapyrus hooks/VM interop.
- Preserve Papyrus semantics, VM ownership, thread affinity, OpenPapyrus 1.1.4.0 ABI safety checks, and standalone offline test coverage (`just check`, `cargo test --workspace --locked`).
- Exclude Mudcrab integration and Batch 3 until requested.
- Relevant files: `crates/wasm-runtime/`, `crates/skyrim-ffi/`, `src/runtime/pex_translator.cpp`, `src/runtime/guest_call.cpp`, `src/plugin/skse_entry.cpp`, `xmake.lua`, `scripts/recipes.ps1`.

## Work

- [ ] Finish Batch 2.5 in-game validation baseline (`ongoing/SR25-windows-skyrim.md`)
- [ ] Remove C++ bytecode codegen from `src/runtime/pex_translator.cpp`, keeping only OpenPapyrus packed-stream decoding and Rust FFI marshaling (or move decoding into Rust)
- [ ] Expand `crates/wasm-runtime` and `crates/skyrim-ffi` to own Wasmtime engines, stores, fuel budgets, and the host callback ABI needed by Skyrim
- [ ] Replace `src/runtime/guest_call.cpp` and `wasmtime.dll` delay-load linkage in `src/plugin/skse_entry.cpp` and `xmake.lua` with the Rust static library
- [ ] Update standalone tests, developer commands, and docs; verify offline and in Skyrim

## Decisions and handoff

- 2026-12-30: User requested Rust-only Wasm (no maintained C++ translator/runtime; C++ only where needed for SKSE and CommonLib) and approved completing Batch 2.5 validation first, then starting this migration.

## Completion

- Pending start after Batch 2.5 completes.
