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

## Blank lines are required

Separate each logical step with one blank line. Apply this to production code, experiments, tests and examples, including code inside closures.

- Leave a blank line after a guard clause before the next check or operation.
- Keep closely related declarations together. Separate them from validation, calculations, side effects and the final result.
- Write one statement per line. Put assignments inside explicit multiline blocks, including unsafe writes.
- Split long conditions at meaningful boundaries. Preserve short-circuit evaluation and error order. Never evaluate a dependent expression before its guard.
- Run the formatter, then read the result. A formatter can leave a dense block untouched. Check that the blank lines still show where each step begins.

## Example 1 · Guard before subtraction

The first check makes the subtraction safe. The next check validates the requested length.

```rust
fn fits(capacity: usize, offset: usize, length: usize) -> bool {
    if offset > capacity {
        return false;
    }

    let remaining = capacity - offset;

    length <= remaining
}
```

## Example 2 · Keep calculation and output separate

Keep the loop, the result and the write visually distinct. This example uses a safe reference. The [Rust bridge](../../../docs/research/phase-a/bridge.rs) shows how to isolate a raw pointer write.

```rust
fn write_result(bytes: &[u8], ticket: u64, output: &mut u64) {
    let mut sum = 0_u64;

    for byte in bytes {
        sum += u64::from(*byte);
    }

    let result = sum ^ ticket;

    *output = result;
}
```

See the [readByte example](../../../docs/development/coding-guide.md#make-control-flow-visible). Check that a zero byte succeeds and an invalid offset fails.

Follow [user control over behavior](../../../AGENTS.md#user-control-over-behavior). Preserve requested and established behavior. Before any unrequested deviation or workaround, stop affected work, explain the concern to the user and wait for their explicit decision.
