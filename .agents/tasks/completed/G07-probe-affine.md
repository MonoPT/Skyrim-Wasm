# G07 · In-process PEX-to-WASM translation for Probe.Affine

Started and completed 2026-12-15.

## Outcome

Implemented an in-process C++ `PackedInstructionStream` decoder and WASM emitter (`src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp`) and wired it into `src/plugin/skse_entry.cpp` with per-`ScriptFunction*` caching and per-call isolated `wasmtime_store_t` execution (`PreparedGuest`).

## Verification

- `just fmt`, `just dist`, `skse-loader-test.exe`, and `just check` (`selection-tests/selector`, `replay/smoke`, `translator-tests/translator`, and all 17 Python tests) passed.
- Deployed `Skyrim-Wasm.dll` (`cf28369b03fd93147c93116a49ac04359cdbe2bb0366a535c83056c3547a63c9`), `wasmtime.dll`, and `skyrim-wasm-guest.wasm` to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins\`.
- In Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0 (`OpenPapyrus.dll` `afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
  - `skyrimwasm.log` recorded `G07 translated and cached probe.Affine (53 bytes).` (`16 -> 41`), `G07 translated and cached probe.Sum (89 bytes).` (`0 -> 0`, `10 -> 45`, `100 -> 4950`, `-1 -> 0`), and `G07 skipped ineligible probe.Divide` (`IDIV` opcode 7) / `probe.Indirect` (`CALLSTATIC` opcode 25).
  - `Papyrus.0.log` recorded `Baseline() = 8`, `Control() = 8`, `Nested(16) = 42`, `Probe.Sum(0/10/100/-1) = 0, 45, 4950, 0`, `Probe.Divide(4) = 25`, and `Probe.Indirect(16) = 41` across both passes.
- Remaining G07 scope: general non-`Probe` scripts (currently gated to `Probe`).
