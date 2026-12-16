# Skyrim-Wasm guest interface

[world.wit](world.wit) defines the proposed Component Model interface for `skyrim:wasm@0.1.0`. The current plugin uses Wasmtime's C API to bind core WebAssembly imports. It does not generate or enforce those bindings from WIT.

| Planned WIT operation | Current core interface | Behavior |
| --- | --- | --- |
| `diagnostics.log` | `env.host_log(ptr, len)` | Reads message bytes from guest memory. |
| `diagnostics.notify` | `env.host_notify(ptr, len)` | Displays an in-game `DebugNotification` from guest memory. |
| `tasks.wait-ms` | `env.host_wait_ms(duration_ms)` | Returns zero on success and traps on cancellation. |
| `game.read-global-i32` | `env.host_read_global_i32(form_id)` | Returns an integer and traps on callback failure. |
| `game.get-actor-value` | `env.host_get_actor_value(form_id, av_index)` | Returns `ActorValueOwner::GetActorValue` (`f32`) and traps on failure. |
| `game.get-ref-pos-z` | `env.host_get_ref_pos_z(form_id)` | Returns `TESObjectREFR::GetPositionZ` (`f32`) and traps on failure. |
| Guest export `run` | `run(i32) -> i32` | Entry point for the Rust example. |

The WIT operations for waiting and reading globals use typed results. The [current callbacks](../src/runtime/guest_call.cpp) use traps for failures. The separate `env.host_native_read` probe has no corresponding operation in this WIT world.

See the [Rust guest](../guests/rust-example/README.md) for a working core module. Candidate tools for future component bindings include Rust's `wit-bindgen`, TinyGo's `wit-bindgen-go` and JavaScript's `jco` and `ComponentizeJS`.
