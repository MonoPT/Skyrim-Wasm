# Phase 1: Rust compiler opcode and operand parity with OpenPapyrus 1.1.4

- Created 2026-12-30 on `rust-port`.
- Completed 2026-12-30 on `rust-port`.
- Proposal: `docs/proposals/rust-parity-and-performance.md`.
- Goal: Implement full OpenPapyrus 1.1.4 opcode and operand semantics across `papyrus-ir`, `papyrus-wasm`, `papyrus-pex`, `skyrim-ffi`, `wasm-runtime`, `src/runtime/pex_translator.cpp`, and `src/plugin/skse_entry.cpp`.

## Work

- [x] Research pinned OpenPapyrus 1.1.4 (`CodeTasklet.cpp`, `Util.cpp`, `VirtualMachine.cpp`) and `CommonLibSSE-OpenPapyrus` (`Variable.cpp`) semantics
- [x] Write proposal `docs/proposals/rust-parity-and-performance.md`
- [x] Extend `papyrus-ir`, `papyrus-pex`, `skyrim-ffi`, and `rust_bridge.h` with `Operand::Null`, `mem(0)` (`self`, read-only), `mem(1)` (`::State`, read/write), 3-arg object cast target type names, and expanded operand validation
- [x] Implement opcode lowering in `papyrus-wasm` and built-in/host callbacks in `wasm-runtime` (`host_bool_to_str`, `host_none_to_str`, `host_str_to_i32`, `host_str_to_f32`, `host_array_eq`, plus existing `host_i32_to_str`, `host_f32_to_str`, `host_obj_to_str`, `host_obj_cast`)
- [x] Update `src/runtime/pex_translator.{h,cpp}`, `src/runtime/guest_call.h`, and `src/plugin/skse_entry.cpp` (`G08ReadMemberStrCallback` for `mem(1)`, `G08ArrayEqCallback`, `G08ArrayFindCallback` null-object match, `G08ObjCastCallback` using `VirtualMachine::CastObject`, and `member_type_names` for object casts)
- [x] Add offline tests in `crates/wasm-runtime/tests/host_execution.rs`, `tests/translator.cpp`, `tests/rust_bridge.cpp`, and `tests/test_rust_port.py`
- [x] Update `docs/compatibility/opcodes.md`
- [x] Verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, and `rust-validation-plugin`

## Verification

- `just fmt`: clean (0 remaining diffs)
- `just check`: all format/lint checks (`clang-format`, `rustfmt`, `ruff`, `clang-tidy`), Rust workspace tests (22 tests across `papyrus-ir`, `papyrus-pex`, `papyrus-wasm`, `skyrim-ffi`, `wasm-runtime`), 6 C++ Xmake test suites (`translator`, `rust_bridge`, `rust_runtime`, `selection`, `replay`), 2,326 native comparisons, and 51 Python tests passed
- `just dist`: built `dist/SKSE/Plugins/Skyrim-Wasm.dll` cleanly
- `xmake build skse-loader-test rust-validation-plugin` and `skse-loader-test.exe dist\SKSE\Plugins\Skyrim-Wasm.dll`: passed
- Not yet tested in-game with Skyrim SE / OpenPapyrus 1.1.4.0

## Decisions and handoff

- 2026-12-30: User approved writing the proposal and implementing Phase 1 (opcode parity verified against OpenPapyrus).
- Next phases in `docs/proposals/rust-parity-and-performance.md` (Phase 2 limits/cleanups, Phase 3 `InstancePre` performance, Phase 4 live verification) await user direction.
