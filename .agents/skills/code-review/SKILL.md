---
name: code-review
description: Use when reviewing a diff before delivery.
---

# Code review

Map each changed behavior to a user request. Inspect lifetimes, failure paths, scope and readability. Report findings with location and impact.

## Example

A new catch block returning zero can hide a failure. Flag it even if the happy path passes.

## Verification

Compare previous and current error outcomes and inspect tests for weakened assertions.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
