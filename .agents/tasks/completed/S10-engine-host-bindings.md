# S10 · CommonLibSSE-NG engine host bindings & in-game evaluation

- **Priority:** Open M3 slice (`S10`)
- **Started / last updated:** 2026-12-16 (completed)
- **Requested outcome and acceptance criteria:**
  - Expose `host_get_actor_value(form_id, av_index) -> f32`, `host_get_ref_pos_z(form_id) -> f32`, and `host_notify(ptr, len)` using `CommonLibSSE-NG` (`RE::Actor::AsActorValueOwner()->GetActorValue`, `RE::TESObjectREFR::GetPositionZ`, `RE::DebugNotification`) on the Skyrim main thread.
  - Align `wit/world.wit`, `wit/README.md`, `guest_call.h`/`guest_call.cpp`, `guests/rust-example`, and `tests/translator.cpp`.
  - Evaluate both S10 compiler coverage (`CAST`, early `RETURN`) and engine host bindings in Skyrim.
- **Established behavior to preserve:**
  - `Probe.RustGuest(x)` still returns `x + TimeScale` (`36` for `x = 16`), and all `G01–G10`, `G12`, `S6`, `S8` checks remain green.

## Work

- [x] Add `diagnostics.notify`, `game.get-actor-value`, and `game.get-ref-pos-z` to `wit/world.wit` and `wit/README.md`.
- [x] Add `get_actor_value`, `get_ref_pos_z`, and `notify` callbacks to `PreparedGuest::HostCallbacks` (`guest_call.h` / `guest_call.cpp`).
- [x] Implement `RunMainThreadTask` and `CommonLibSSE-NG` callbacks in `src/plugin/skse_entry.cpp`.
- [x] Update `guests/rust-example/src/lib.rs` and `TestHostCallbacks()` in `tests/translator.cpp`.
- [x] Run `just fmt`, `just check`, `just dist`, `cargo build`, and evaluate in Skyrim.

## Decisions and handoff

- User decision (2026-12-16): Implement engine host bindings first and evaluate both compiler coverage and bindings together in Skyrim.
- Progress, blockers, remaining work and next action: Complete.

## Completion

- Checks, results and limitations:
  - `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, and `cargo build` (`rust_example.wasm`) passed.
  - Skyrim `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0`:
    - `skyrimwasm.log`: `G08 translated and cached probe.CastAndEarly (109 bytes, hash=533d913793730ccc)`, `read_global_i32(0x0000003a) -> 20 (ok=1)`, `get_actor_value(0x00000014, av=24) -> 100.00 (ok=1)`, `get_ref_pos_z(0x00000014) -> -143.00 (ok=1)`, `[notify] Skyrim-Wasm: Rust guest verified`, `S8 Probe.RustGuest resumed(16) -> 36`.
    - `Papyrus.0.log`: `[PhaseE]` passes 1 & 2 (`8, 8, 42`), `[S10] CastAndEarly(3,1.75,false)=4 expected=4`, `[S10] CastAndEarly(0,2.5,true)=2 expected=2`, `[S10] RustGuest(16)=36 expected=36`.
- Outcome and completion date: Completed 2026-12-16.
