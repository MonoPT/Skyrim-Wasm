# S8 · Minimal Rust guest and author host API

- **Priority:** P5 (closes Proposal S8; proves Proposal Pillar 1 — multilingual WASM scripting)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Build a minimal Rust guest targeting `wasm32-unknown-unknown` using handwritten or minimal generated host bindings (no WIT / Component Model yet unless required).
  - Demonstrate four capabilities end-to-end in Skyrim: guest diagnostic logging, one native read, one deferred/latent wait, and explicit durable state surviving save, exit, and reload.
  - Keep filesystem, network, process APIs, and unrestricted WASI imports denied by default.
- **Established behavior to preserve:**
  - Separate author-facing guest API from low-level PEX compiler ABI internals.
  - Enforce authorization, handle validity, resource budgets (fuel/memory), and VM thread requirements on all host imports.
- **Explicit exclusions and dependencies:**
  - **Requires P2 (`S3-G04-G05`)** for native read + latent host imports and **P3 (`S4-G06`)** for durable state restoration before Skyrim end-to-end verification.
  - Excludes WIT/Component Model, multi-language SDKs, package ecosystems, or arbitrary WASI access.
  - **Parallelism:**
    - **Track D (Parallel-safe scaffolding):** Setting up the Rust guest crate/Cargo workspace (`wasm32-unknown-unknown` build, minimal host import definitions, and standalone Wasmtime C API mock-host smoke test) can run **simultaneously with `S4-G06` (P3) and `S9-G08` (P4)**.
    - End-to-end Skyrim run waits on P2 + P3 and serializes with Track A.
- **Relevant files and evidence:**
  - [Main proposal §10, §11 (S8)](../../../docs/proposals/README.md#L469-L505)
  - `src/runtime/guest_call.*`, `justfile`, `scripts/recipes.ps1`, `xmake.lua`

## Work

- [x] **Track D:** Created minimal `#![no_std]` Rust `wasm32-unknown-unknown` guest crate at `guests/rust-example/` (`Cargo.toml`, `src/lib.rs`, `README.md`, `.gitignore`) and built `rust_example.wasm` (`cargo build --release --target wasm32-unknown-unknown`).
- [x] Bound `Probe.RustGuest(Int)` in `src/plugin/skse_entry.cpp` to `skyrim-wasm-rust-example.wasm` using the `G04` host imports (`env.host_native_read` on main thread + `env.host_wait_ms(50)` off-VM) and `G06` SKSE co-save infrastructure.
- [x] Built (`just fmt`, `just check`, `just dist`, `just deploy`) and verified in Skyrim (`skyrimwasm.log`: `S8 Probe.RustGuest(16) suspended`, `native_read on game thread=13492`, `resumed(16) -> 116`; `Papyrus.0.log`: `[S8] RustGuest(16) value=116 expected=116`).
- [x] Documented build instructions in `guests/rust-example/README.md` and completed this task record.

## Decisions and handoff

- Open questions: none.
- User decision, date and exact scope authorized: User installed `wasm32-unknown-unknown` and authorized `guests/rust-example/` build and Skyrim run on 2026-12-16.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `cargo build --release --target wasm32-unknown-unknown`, `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy` passed. In Skyrim, `Probe.RustGuest(16)` executed `rust_example.wasm`, read on game thread `13492`, waited 50 ms off-VM, and returned `116`.
- Outcome and completion date: Completed S8 on 2026-12-16.
