# G10 · Multi-plugin registration API

- **Priority:** Open Phase E / M1 gate (`G10` / `S7`)
- **Started / last updated:** 2026-12-16 (completed)
- **Requested outcome and acceptance criteria:**
  - Expose a minimal, versioned C ABI (`SkyrimWasmApiV1` via `SKSEMessagingInterface::Dispatch` on `PostPostLoad` and exported `SkyrimWasm_GetApiV1`) allowing external SKSE plugins to register/unregister `.wasm` guest modules mapped to `(script_name, function_name)` global `Int -> Int` Papyrus entry points.
  - Dispatch matched calls through Wasmtime with `host_log`, `host_read_global_i32`, and `host_wait_ms` support, honoring `Skyrim-Wasm.ini` selection rules and world-epoch cancellation, and keep lifetime safe under concurrent `unregister_guest`.
  - Verify API exports, registration/conflict/unregistration error handling, and mock SKSE loader checks offline.
- **Established behavior to preserve:**
  - All existing `G01–G09`, `G12`, `S6`, and `S8` paths continue working unchanged.

## Work

- [x] Define `src/plugin/skyrim_wasm_api.h` (`SkyrimWasmApiV1`, `kSkyrimWasmApiVersion`, `kSkyrimWasmApiMessageType`).
- [x] Implement external guest registry, `SkyrimWasm_GetApiV1` export, `PostPostLoad` messaging broadcast, and async dispatch in `src/plugin/skse_entry.cpp`.
- [x] Add multi-plugin API checks to `tests/skse_loader.cpp`.
- [x] Run `just fmt`, `just check`, `just dist`, and `skse-loader-test`.
- [x] Build second SKSE consumer plugin (`Skyrim-Wasm-G10-Consumer.dll`) and verify two-plugin registration and async execution in Skyrim (`Probe.G10External(16) -> 216`).

## Decisions and handoff

- User decision (2026-12-16): Continue open phases (`G10`, `G11`).
- Progress, blockers, remaining work and next action: Complete.

## Completion

- Checks, results and limitations:
  - `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, and `skse-loader-test` (`SkyrimWasm_GetApiV1` export check) passed.
  - Skyrim `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` with `Skyrim-Wasm.dll` + `Skyrim-Wasm-G10-Consumer.dll`: `skyrimwasm.log` recorded `G10 registered external guest mod='g10-consumer' -> Probe.G10External`, `G10 g10-consumer(16) suspended (stackID=2867, epoch=4, vm_thread=20456)`, and `G10 g10-consumer resumed(16) -> 216 (stackID=2867, thread=16892)`; `Papyrus.0.log` recorded `[G10] G10External(16)=216 expected=216`.
  - Limitations: Missing-provider and incompatible-version branches in `g10_consumer_plugin.cpp` are verified by code inspection; in-game run exercised the compatible two-plugin registration and async round-trip.
- Outcome and completion date: Completed 2026-12-16.
