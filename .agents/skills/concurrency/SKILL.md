---
name: concurrency
description: Use when changing scheduling or asynchronous execution.
---

# Concurrency

Identify the permitted thread and owner of each operation. Trace cancellation, shutdown and late completion.

## Example

Test a completion arriving after a reload. Avoid using a stale VM handle or resuming a frame twice.

## Verification

Exercise both event orders deterministically and compare observable effects with the contract.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
