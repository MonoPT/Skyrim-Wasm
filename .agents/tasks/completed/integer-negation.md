# Translate Papyrus integer negation

Started 2026-12-15. Extend the standalone translator and reference interpreter to INEG, check an actual Caprica fixture and prepare the R22 live capture checklist. Keep the existing Probe fixture and trace contract intact.

- [x] Read the 1.1.0 handler and compiler flags.
- [x] Compile the fixture and verify accepted operands, rejection cases and signed boundaries.
- [x] Document source evidence and the capture procedure.

## Completion

2026-12-15. Added the standalone INEG decoder, lowering and reference operation. The compiled Caprica fixture decoded identically after clearing compile metadata. All eight vectors passed through the interpreter, Wasmtime and native replay, including both signed boundaries. Verified all six freshly compiled scripts, 2,326 existing native comparisons, 13 Python tests, Ruff, just formatting and Git whitespace checks. INEG wraparound follows the pinned 1.1.0 source and compiler flags. No in-game result was measured.
