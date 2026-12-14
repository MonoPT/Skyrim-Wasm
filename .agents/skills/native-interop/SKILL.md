---
name: native-interop
description: Use when changing C++, Rust or WASM interfaces.
---

# Native interop

Document layout, lengths, ownership, error mapping and release rules on both sides. Check bounds before access.

## Example

For a borrowed buffer, document when the borrow ends. Never retain a pointer beyond that lifetime or unwind across an unsupported boundary.

## Verification

Check layout agreement, empty and oversized inputs, and cleanup on every exit.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
