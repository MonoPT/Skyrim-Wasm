---
name: readable-code
description: Use when writing or reviewing source code, tests, or documentation examples to keep names, formatting, and control flow clear.
---

# Write readable code

1. Identify what the caller needs to know. Name functions for their action and variables for their meaning. Include units where they matter.
2. Write expanded source. Never compress or minify code. Use one statement per line, consistent indentation, and explicit blocks for branches.
3. Handle invalid inputs early. Give complex conditions descriptive names and keep the normal path easy to follow.
4. Explain a surprising constraint in a comment when the code alone cannot convey it. Remove comments that simply repeat the operation.
5. Read the result in order. Check that each branch has an obvious outcome and that formatting preserves the expanded structure.

See the [readByte example](../../../docs/development/coding-guide.md#make-control-flow-visible). Check that a zero byte succeeds and an invalid offset fails.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
