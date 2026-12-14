---
name: incremental-development
description: Use when planning or implementing a change.
---

# Incremental development

Define one observable outcome and exclusions. Capture the baseline, make the smallest complete change and review the diff.

## Example

For a scalar return probe, use a self-authored caller. Avoid adding a compiler or generic runtime interface.

## Verification

Confirm the caller receives the expected value and unrelated calls remain unchanged.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
