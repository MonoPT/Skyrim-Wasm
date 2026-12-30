# SR03 · Port synchronous and resumable translation

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR02
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [ ] Extend lowering by opcode family using the existing opcode matrix. Include properties, state changes, parent calls and a wait with retained locals.
- [ ] Account for all 36 opcodes. Compare returns, side effects, suspension order and rejection reasons with C++ and interpreter traces. Mark unverified cases explicitly.
- [ ] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.
