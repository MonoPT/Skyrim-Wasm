# TwistedModding/skyrim-rs reference notes

15 December 2026 · [Research index](../README.md) · [OpenPapyrus source map](README.md)

Read-only inspection of [TwistedModding/skyrim-rs](https://github.com/TwistedModding/skyrim-rs/tree/02a5266cf24afcd19f258990fbd86d47a3dcd198) at commit `02a5266cf24afcd19f258990fbd86d47a3dcd198`. Nothing from that repository was compiled or executed.

## Licensing and scope boundary

* **License incompatibility.** `skyrim-rs` uses **MPL-2.0 "Incompatible With Secondary Licenses" (Exhibit B)** (`LICENSE`, `README.md` lines 58–60), which prohibits relicensing any part under the GPL, LGPL, or AGPL. Because Skyrim-Wasm uses **GPL-3.0**, never copy or adapt code from `skyrim-rs` into Skyrim-Wasm. Use it solely as a behavioral reference.
* **Different runtime target.** `skyrim-rs` targets **Skyrim Special Edition 1.7.104** with its own Rust plugin host (`skyrim_runtime_extender.dll`) and optional `dinput8.dll` proxy (`crates/standalone/README.md`). Skyrim-Wasm targets **Steam Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0**.

## Observations relevant to Skyrim-Wasm

### Papyrus VM threading and latent calls

From `crates/skyrim/src/papyrus.rs` (lines 20–41):

* **Game-thread requirement for VM calls.** Calling into `BSScript::Internal::VirtualMachine` from a non-game thread crashed the game because the VM allocates stacks through its per-thread memory manager. `skyrim-rs` enforces a `GameThread` token at compile time for `call_static` and `new_object`.
* **Worker-thread completion callbacks.** `IStackCallbackFunctor` callbacks run on rotating VM worker threads, not the main thread, so callback handlers must synchronize shared state.
* **Cross-thread latent completion.** A latent native returns immediately and lets `Latent::complete` call `VirtualMachine::ReturnFromLatent` (vtable slot 43) later from any thread. This matches the G04–G05 design questions in Skyrim-Wasm (testing owner thread, duplicate completion, and reload cancellation).

### Save and load ordering

From `crates/skyrim/src/save.rs` (lines 9–14, 31–44, 68–71):

* **Save deadlock.** Calling `BGSSaveLoadManager::Save` while the main loop is waiting on the Papyrus VM deadlocks; `skyrim-rs` restricts manual saves to the main thread right after `ProcessSaveLoadRequests`.
* **Save name timing.** `BGSSaveLoadManager::currentSaveName` is updated only at the end of a load—on some runtimes after `TESLoadGameEvent`. `skyrim-rs` reads the loading save name from SKSE's `PRE_LOAD_GAME` message, drops mod state when `SaveLoadEvent` reports `{load, not done}`, and restores state at `TESLoadGameEvent`. Keep this ordering in mind for G06 save/reload persistence tests.

### Hook creation order and Address Library

* **Two-step detour setup (`crates/hook/src/lib.rs` lines 69–108).** `Hook::create` stores the trampoline before `Hook::enable` activates the detour, preventing concurrent threads from entering a detour before its original target is readable.
* **Address Library reader (`crates/versionlib/src/lib.rs` lines 1–60).** Implements standalone parsing for Address Library formats 1, 2 (delta stream), and 5 (dense table). Not needed while Skyrim-Wasm hooks `OpenPapyrus.dll` by verified SHA-256 and RVA, but a useful reference if `SkyrimSE.exe` offsets are ever needed directly.
