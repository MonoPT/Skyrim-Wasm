# SR01 · Call the Rust compiler from C++

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — Existing Xmake and Cargo toolchains
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [ ] Compile a self-authored integer addition through a Rust API and the C bridge. Run both modules under the existing Wasmtime host.
- [ ] Compare with the interpreter, reject malformed operands and mismatched ABI versions, and check result cleanup. Verify standalone Linux and Windows x64 plugin linkage and a controlled in-game call.
- [ ] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.
