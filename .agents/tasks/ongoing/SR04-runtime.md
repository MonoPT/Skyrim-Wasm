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

2026-12-30. Start dependency preparation for the isolated Rust-owned runtime test build. Baseline 56b9c68 uses Wasmtime 48.0.11 C API. Exercise the same wait as SR03, then test budgets and continuation lifecycle. No deployment.

Rust Session owns the Wasmtime store, fuel and one-page memory. Four standalone tests passed for a wait retaining 48 and returning 55, cancellation, stale and duplicate tickets, damaged saves, reload, traps and fuel exhaustion. The SW01 image is single-use and bound to the current session. It is not a game save. Next add the isolated C++ runtime host and verify linkage.
