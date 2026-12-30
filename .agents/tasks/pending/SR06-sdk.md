# SR06 · Run a directly authored Wasm mod

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR04
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [ ] Define the smallest versioned guest interface for a notification and a wait. Adapt the Rust guest example.
- [ ] Run the guest on two hosts, deny an undeclared capability and verify cancellation. Keep compiler internals private.
- [ ] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.
