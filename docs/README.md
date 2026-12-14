# Coding guide

Keep project documentation in `docs/`. Link new guides from this page. The examples below use JavaScript for illustration and do not establish a project language.

## Make control flow visible

Keep source and examples expanded. Never minify, compress, or obfuscate them. Put each statement on its own line, use braces for branches, and separate validation from the successful path. Avoid nested ternaries and chains that hide side effects.

For example, a reader needs to distinguish an invalid byte offset from a valid byte whose value happens to be zero.

```js
function readByte(bytes, offset) {
    if (!Number.isInteger(offset)) {
        throw new TypeError("Byte offset must be an integer");
    }

    if (offset < 0 || offset >= bytes.length) {
        throw new RangeError("Byte offset is outside the buffer");
    }

    return bytes[offset];
}
```

The check uses the buffer length directly. A truthiness check on the byte would reject zero. Name quantities with units when the units might be ambiguous, such as `offsetBytes` and `timeoutMs`.

## Keep changes local

Separate data interpretation from input and output. For example, a decoder can accept bytes directly. Its caller decides how to load them and how to report errors. Keep the byte order explicit so a reader can verify it without looking up a default.

```js
function decodeRecordCount(headerBytes) {
    const lowByte = readByte(headerBytes, 0);
    const highByte = readByte(headerBytes, 1);

    // The header stores the count in little-endian order.
    return lowByte + highByte * 256;
}
```

Keep format rules in the decoder. If the format changes, the loader should still be able to pass the same kind of buffer. Introduce a shared helper when multiple callers need the same rule.

## Verify behavior

Use small inputs with independently calculated expectations. Include a case that would fail if the byte order were reversed.

| Call | Expected result | Reason |
| --- | --- | --- |
| `readByte([0], 0)` | 0 | Zero is a valid byte |
| `readByte([7], 1)` | RangeError | The end offset is exclusive |
| `readByte([7], 0.5)` | TypeError | Offsets must be integers |
| `decodeRecordCount([1, 2])` | 513 | The second byte contributes 512 |
| `decodeRecordCount([1])` | RangeError | The header is incomplete |

For a bug fix, capture the failing case first. For a refactor, check the same inputs before and after the change. Update the documented contract whenever behavior intentionally changes.
