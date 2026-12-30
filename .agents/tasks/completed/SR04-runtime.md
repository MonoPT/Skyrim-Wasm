# SR04 · Share Wasmtime execution across hosts

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR03
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [x] Move store ownership into Rust for a test build. Route a latent operation through the C++ host and a standalone Rust host.
- [x] Verify one runtime linkage, budget exhaustion, traps, cancellation, save and reload, stale completions and exactly one resume without duplicated effects.
- [x] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.

2026-12-30. Start dependency preparation for the isolated Rust-owned runtime test build. Baseline 56b9c68 uses Wasmtime 48.0.11 C API. Exercise the same wait as SR03, then test budgets and continuation lifecycle. No deployment.

Rust Session owns the Wasmtime store, fuel and one-page memory. Four standalone tests passed for a wait retaining 48 and returning 55, cancellation, stale and duplicate tickets, damaged saves, reload, traps and fuel exhaustion. The SW01 image is single-use and bound to the current session. It is not a game save. Next add the isolated C++ runtime host and verify linkage.

Completed the isolated test build 2026-12-30. Linux just check passed 14 Rust tests, 6 native targets and 50 Python tests. The C++ test host uses the runtime feature and V1 session ABI. Verified return 55 after a saved wait, failed reload on damage, stale completion rejection, cancellation and fuel exhaustion. Cargo tree shows one Wasmtime 48.0.11 dependency in the runtime build and none in the default compiler. ldd shows no Wasmtime shared library in rust-runtime-tests. Reviewed diffs, docs and ownership. The test runtime accepts only the documented wait profile. No Windows, SKSE deployment, live interpreter or game save claims. Batch 2 standalone work is complete. SR05 and SR06 remain pending for Batch 3.
