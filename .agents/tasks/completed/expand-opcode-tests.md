# Expand opcode conformance tests across all 36 Papyrus opcodes

- Created: 2026-12-30 on `rust-port`.
- Completed: 2026-12-30 on `rust-port`.
- Goal: Verify every Papyrus opcode (`0..=35`), type conversion, boundary condition, and error path compiles to WebAssembly and executes correctly in Wasmtime against pinned OpenPapyrus 1.1.4 semantics across all three entry paths (Rust IR/runtime, C++ packed bytecode bridge, and `.pex` binary converter).

## Work

- [x] Audit existing opcode test gaps across `0..=35`
- [x] Add exhaustive 36-opcode Rust Wasm conformance suite (`crates/wasm-runtime/tests/opcode_conformance.rs`) with a stateful OpenPapyrus `MockVm`
- [x] Expand packed OpenPapyrus bytecode tests in `tests/translator.cpp` (`TestFullPackedOpcodeCoverage`)
- [x] Expand `.pex` binary converter tests in `tests/test_rust_port.py` (`test_object_cast_array_eq_and_reserved_members_from_pex`)
- [x] Update `docs/compatibility/opcodes.md`
- [x] Verify with `just fmt` and `just check`

## Verification

- `just fmt`: clean
- `just check`: passed (`clang-format`, `rustfmt`, `ruff`, `clang-tidy`, 35 Rust tests including 10 `opcode_conformance` tests, all 6 C++ Xmake tests, 2,326 native comparisons, and 52 Python tests)
- All tests run real compiled Wasm bytecode inside Wasmtime 48.0.11; live Skyrim SE / OpenPapyrus 1.1.4.0 in-game verification remains separate.
