# Prepare the R22 recorder and integer comparison fixtures

Started 2026-12-15. Generate a batched Papyrus capture driver from the existing manifest and parse caller-observed returns. Keep VM evidence explicit. Verify integer LTE, GT and GTE against OpenPapyrus 1.1.0 and cover wraparound in standalone tests.

- [x] Compile the generated capture driver and test the parser.
- [x] Compile and verify comparison fixtures.
- [x] Document limits and verify the changes.

## Completion

2026-12-15. Caprica 0.3.0 compiled the full generated driver and the standalone comparison fixture. Inspected 2,326 compiled record calls and confirmed their order and input mapping, including signed endpoint helpers. A synthetic full log extracted all cases and passed the native comparator after adding explicitly synthetic VM evidence. The 21 comparison vectors matched the expected results, the reference interpreter and native replay. All 17 Python tests and formatting, lint and whitespace checks passed. The driver and the integer comparisons still need in-game verification.
