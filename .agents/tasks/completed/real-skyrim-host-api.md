# Real Skyrim game-state host API (TESGlobal + host_log)

- **Priority:** Next (first real Skyrim engine bindings matching `wit/world.wit`)
- **Started / last updated:** 2026-12-16 (ongoing)
- **Requested outcome and acceptance criteria:**
  - Parse Skyrim `1.6.1170.0` Address Library (`versionlib-1-6-1170-0.bin`) cleanly with offline unit tests.
  - Resolve `TESForm::LookupByID` and read a real `TESGlobal` (`TimeScale` `0x0000003A` / `GameDaysPassed` `0x00000039`) on an `SKSETaskInterface::AddTask` thread.
  - Expose `host_log` and `host_read_global_i32(form_id)` in `PreparedGuest::HostCallbacks` (`guest_call.*`) and `skse_entry.cpp`, matching `wit/world.wit` (`skyrim:wasm@0.1.0`).
  - Update `guests/rust-example/` to log via `host_log` and read `TimeScale` (`0x0000003A`, expected `20`) in Skyrim.
  - Document `wit/` in `README.md` and `docs/proposals/integration.md` so all agents stay in sync.
- **Established behavior to preserve:**
  - Keep `host_native_read` and `host_wait_ms` working for `G04`/`G05`/`G12`.
  - Keep standalone `just check` green without Skyrim installed.

## Work

- [x] Documented `wit/` in `README.md` and `docs/proposals/integration.md`.
- [x] Verified `versionlib-1-6-1170-0.bin` format 2 and `TESForm::LookupByID` (AE ID `14617` -> `RVA 0x1e01a0`) / `TESGlobal` offsets (`+0x1A`, `+0x34`).
- [x] Implemented `src/plugin/address_library.h` with synthetic format-2 unit tests in `tests/selection.cpp`.
- [x] Added `host_log` and `host_read_global_i32` to `guest_call.*` and `skse_entry.cpp`, and updated `guests/rust-example/src/lib.rs` to log and read `TimeScale` (`0x0000003A`).
- [x] Ran `cargo build --release --target wasm32-unknown-unknown`, `just fmt`, `just check`, `just dist`, `just deploy`, and verified in Skyrim (`[guest] rust-example: reading TimeScale (0x3A)`, `read_global_i32(0x0000003a) -> 20`, `[REAL_API] RustGuest(16)=36 LatentRead(16)=116`).

## Decisions and handoff

- User decision (2026-12-16): Selected real Skyrim game-state read (`TESForm::LookupByID` + `TESGlobal` + `host_log`) and requested documenting `wit/` so agents stay in sync.
- **Registered requirement (2026-12-16):** Keep the minimal `address_library.h` reader (`REL::ID(14617)`) for this single-global proof on `1.6.1170`, and adopt `CommonLibSSE-NG` when expanding to multiple engine types (`Actor`, `TESObjectREFR`, etc.) or `G11` multi-runtime support.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `cargo build --release --target wasm32-unknown-unknown`, `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy`, and `git diff --check docs/ .agents/ wit/` passed. In Skyrim, `RustGuest(16)` logged via `host_log`, read `TimeScale` (`20`), and returned `36`.
- Outcome and completion date: Completed on 2026-12-16.
