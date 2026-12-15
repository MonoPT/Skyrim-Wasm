# G07 · In-process PEX-to-WASM translation for Probe.Affine

Started and completed 2026-12-15.

## Outcome

Implemented an in-process C++ `PackedInstructionStream` decoder and WASM emitter (`src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp`) and wired it into `src/plugin/skse_entry.cpp` with per-`ScriptFunction*` caching and per-call isolated `wasmtime_store_t` execution (`PreparedGuest`).

## Verification

- `just fmt`, `just dist`, `skse-loader-test.exe`, and `just check` (`selection-tests/selector`, `replay/smoke`, `translator-tests/translator`, and all 17 Python tests) passed.
- Deployed `Skyrim-Wasm.dll` (`4da4d315a3f5401d07463d5f37a0e066c6c895fa3e696eb5b404c24d9f4322dd`), `wasmtime.dll`, and `skyrim-wasm-guest.wasm` to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins\`.
- In Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0 (`OpenPapyrus.dll` `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
  - `skyrimwasm.log` recorded `G07 translated and cached probe.Affine (53 bytes).` and four `G07 probe.Affine(16) -> 41` executions across VM worker threads (`23684`, `7432`, `15536`).
  - `Papyrus.0.log` recorded `Baseline() = 8`, `Control() = 8`, and `Nested(16) = 42` on every pass.
- Remaining G07 scope: in-game verification of `Probe.Sum` (loop), ineligible `Probe.Divide`/`Probe.Indirect` fallback, and general non-`Probe` scripts.
