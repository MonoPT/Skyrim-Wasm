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

- [ ] **Track D (Parallel-safe once P2 host import signatures take shape):** Create minimal Rust `wasm32-unknown-unknown` guest crate and build recipe/check, plus a standalone Wasmtime C API smoke test with mock host imports.
- [ ] Wait for P2 (`S3-G04-G05`) and P3 (`S4-G06`) host contracts to land, then bind the Rust guest to the real Skyrim host imports (log, native read, latent wait, explicit durable state).
- [ ] Build (`just check`, `just dist`, `just deploy`) and verify all four capabilities plus save/exit/reload in Skyrim.
- [ ] Update documentation (`README.md` / guide) if new Rust toolchain prerequisites are added, and complete this task record.

## Decisions and handoff

- Open questions: Confirm guest Rust toolchain target (`wasm32-unknown-unknown`) and host import ABI once P2/P3 complete.
- User decision, date and exact scope authorized: pending P2/P3 and user start.
- Progress, blockers, remaining work and next action: `guests/rust-example/` (`Cargo.toml`, `src/lib.rs`, `.gitignore`) created and verified with `cargo check` and `rustfmt --check` on 2026-12-16. Blocked on installing the `wasm32-unknown-unknown` Rust target (`rustup target add wasm32-unknown-unknown`) before building `.wasm` and running end-to-end in Skyrim.

## Completion

- Checks, results and limitations:
- Outcome and completion date:
