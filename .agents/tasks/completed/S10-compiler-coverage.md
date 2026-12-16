# S10 · PEX compiler coverage expansion

- **Priority:** Open M3 slice (`S10`)
- **Started / last updated:** 2026-12-16 (completed)
- **Requested outcome and acceptance criteria:**
  - Expand `pex_translator.cpp` to support `NOP` (0), scalar `CAST` (14, `Int`/`Float`/`Bool` conversions), and early `RETURN` (26) inside structured control flow.
  - Add unit tests in `tests/translator.cpp` covering `NOP`, all scalar `CAST` pairs (including negative/float truncation and bool truthiness), and early `RETURN`.
  - Update `docs/compatibility/opcodes.md` and run `just fmt` + `just check`.
- **Established behavior to preserve:**
  - Non-scalar `CAST` targets/sources fall back cleanly to OpenPapyrus.
  - All existing `G01–G10`, `G12`, `S6`, and `S8` checks remain green.

## Work

- [x] Add `Opcode::kNop`, `Opcode::kCast` (scalar `Int`/`Float`/`Bool`), and early `Opcode::kReturn` to `src/runtime/pex_translator.cpp`.
- [x] Add `TestCastNopAndEarlyReturn()` (and update `TestRejections()` for non-scalar `CAST`) in `tests/translator.cpp`.
- [x] Update `docs/compatibility/opcodes.md`.
- [x] Run `just fmt`, `just check`, and `just dist`.

## Decisions and handoff

- User decision (2026-12-16): Start S10 compiler coverage.
- Progress, blockers, remaining work and next action: Complete.

## Completion

- Checks, results and limitations:
  - `just fmt`, `just check` (3/3 C++ tests including `translator-tests`, 17/17 Python tests), and `just dist` passed.
  - Note: In-game Caprica-compiled `CAST` / early `RETURN` fixture check can be batched with the next Skyrim run.
- Outcome and completion date: Completed 2026-12-16.
