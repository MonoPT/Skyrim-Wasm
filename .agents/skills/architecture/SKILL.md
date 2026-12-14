---
name: architecture
description: Use when designing module boundaries.
---

# Architecture

Map dependencies, resource owners and lifetimes. Compare alternatives and document approved decisions with their costs.

## Example

Keep a byte decoder independent of the file loader. Avoid introducing a VM dependency into the decoder.

## Verification

Trace one success and one failure across each boundary and identify who releases resources.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
