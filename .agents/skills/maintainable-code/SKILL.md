---
name: maintainable-code
description: Use when designing, modifying, refactoring, or reviewing code to keep responsibilities separate and verify behavior.
---

# Keep changes maintainable

1. Trace callers and identify accepted inputs, returned values, errors, and side effects. State which behavior should change.
2. Give each function one responsibility. Keep file access and user interaction outside data transformations.
3. Reuse an existing rule when its meaning matches. Avoid introducing abstractions for hypothetical callers.
4. Exercise a normal case, a boundary, and a failure. For refactors, compare behavior before and after. Keep tests as readable and expanded as production code.
5. Review the diff for unrelated edits. Update affected guides in the relevant topic folder under `docs/` and report which checks ran.

See the [decoder example](../../../docs/development/coding-guide.md#keep-changes-local). A byte-order change belongs in the decoder and its tests. The loader should remain unchanged.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
