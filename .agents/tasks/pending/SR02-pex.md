# SR02 · Convert PEX through the shared IR

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR01
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [ ] Inspect the pinned Mudcrab parser and isolate the smallest reusable mapping. Feed the same addition from disk and packed input to the compiler.
- [ ] Compare results and types, reject truncated PEX and confirm the converter builds without Skyrim or Bevy. Record parser provenance.
- [ ] Review the diff and record evidence and limitations.

## Decisions and handoff

Pending. Start by confirming the dependency and capturing the current fixture behavior.
