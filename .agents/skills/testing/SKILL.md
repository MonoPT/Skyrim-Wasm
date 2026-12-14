---
name: testing
description: Use when writing or running tests.
---

# Testing

Capture the original result. Exercise normal, boundary and failure cases. Compare observable effects across integration points.

## Example

For a truncated header, assert the established error. Never update a fixture just to match a new result.

## Verification

For a regression, reproduce the failure before the fix and run the same case afterward alongside neighboring cases.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
