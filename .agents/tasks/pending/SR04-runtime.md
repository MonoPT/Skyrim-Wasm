# SR04 · Share Wasmtime execution across hosts

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR03
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [ ] Move store ownership into Rust for a test build. Route a latent operation through the C++ host and a standalone Rust host.
- [ ] Verify one runtime linkage, budget exhaustion, traps, cancellation, save and reload, stale completions and exactly one resume without duplicated effects.
- [ ] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.
