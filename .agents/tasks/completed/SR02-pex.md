# SR02 · Convert PEX through the shared IR

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — SR01
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [x] Inspect the pinned Mudcrab parser and isolate the smallest reusable mapping. Feed the same addition from disk and packed input to the compiler.
- [x] Compare results and types, reject truncated PEX and confirm the converter builds without Skyrim or Bevy. Record parser provenance.
- [x] Review the diff and record evidence and limitations.

## Decisions and handoff

Started 2026-12-30. Rust IR and compiler available in 2a9a01b. Packed execution pending SR01 verification.

Completed 2026-12-30 for the scalar subset. Inspected Mudcrab f3811df. A self-authored disk PEX compiled via compile_scalar and returned 42 for 49 in Wasmtime, matching the packed test. Cargo tests reject every truncated prefix, invalid indices and wrong return identifiers. No Bevy or Skyrim required. No claim of retail equivalence.
