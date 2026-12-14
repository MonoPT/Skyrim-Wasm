---
name: backward-compatibility
description: Use when changing observable behavior or persisted data.
---

# Backward compatibility

Inventory supported callers, save versions, error outcomes and side effects. Run the same fixtures before and after the change.

## Example

Load a disposable prior save with suspended work. Avoid silently dropping a continuation when decoding fails.

## Verification

Compare values, event order and resume counts. Report differences outside approved scope to the user.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
