# S9 / G08 · General PEX selection, hash-keyed cache, and expanded scalar opcodes

- **Priority:** P4 (closes Proposal S9 and Phase E G08; unlocks safe multi-mod pure-compute acceleration)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Replace the `Probe`-only script gate with safe, opt-in/general selection for pure-compute Papyrus functions.
  - Key cached modules by resolved bytecode hash + script/state/function identity (never function name alone; see [R25](../../../docs/research/phase-f/README.md#L50-L56)).
  - Add a global disable switch, script/function allow/deny configuration, and compact rejection-reason logging ([proposal §9.4](../../../docs/proposals/README.md#L459-L468)).
  - Expand `src/runtime/pex_translator.*` coverage for profitable pure-scalar shapes informed by `G09` (multi-argument signatures, `Float`, `Bool`/`NOT`/`CMP_EQ`, forward `JMPT`/`JMPF` branches, and verified `IDIV`/`IMOD` edge cases) and update [opcodes.md](../../../docs/compatibility/opcodes.md).
  - Verify in Skyrim (`G08`) with an unchanged mod, a function-name collision across scripts, and an overridden script in isolated load orders, recording the winning PEX hash and behavior.
- **Established behavior to preserve:**
  - Never restart a failed compiled invocation in the interpreter after side effects; fall back cleanly to OpenPapyrus before execution when ineligible or on compilation failure.
  - Preserve Papyrus semantics (`_stricmp`/float/integer edge cases) verified against live OpenPapyrus before claiming parity.
  - Keep standalone translator and tests independent of Skyrim (`just check` passes offline).
- **Explicit exclusions and dependencies:**
  - **Soft dependency on P1 (`G09`):** `G09` benchmark measurements guide whether store pooling and which opcodes/signatures yield real speedups.
  - Independent of P2 (`S3-G04-G05`) and P3 (`S4-G06`); excludes VM objects/arrays/latent calls in compiled PEX (`C2–C4` / `S6`).
  - **Parallelism:**
    - **Track C (Completely parallel-safe):** Translator expansion (`src/runtime/pex_translator.*`), cache/selection/config logic (`src/plugin/selection.*` or new pure runtime helpers), offline unit tests (`tests/translator.cpp`, `tests/selection.cpp`), and [opcodes.md](../../../docs/compatibility/opcodes.md) updates can run **simultaneously with `G09`, `S3-G04-G05`, `S4-G06`, `S8`, and `doc-status-cleanup`**.
    - Only final `src/plugin/skse_entry.cpp` hook wiring and the Skyrim `G08` run must **serialize** with Track A (`G09` / `S3` / `S4`).
- **Relevant files and evidence:**
  - [Main proposal §9](../../../docs/proposals/README.md#L418-L468)
  - [Opcode matrix](../../../docs/compatibility/opcodes.md)
  - [R23–R25 findings](../../../docs/research/phase-f/README.md#L33-L56)
  - [Phase E G08](../../../docs/research/phase-e/README.md#L97)
  - `src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp`, `src/plugin/selection.h`, `tests/translator.cpp`, `tests/selection.cpp`

## Work

- [x] Move task to `ongoing/` (standalone compiler/test work completed on Track C in parallel; informed by `G09` timing).
- [x] Implement hash + script/state/function identity cache key (`FunctionCacheKey`, `ComputePackedBytecodeHash`), allow/deny/global-disable config (`ParseSelectionConfig`, `IsFunctionAllowed`, optional `Skyrim-Wasm.ini`), and structured skip logging with standalone tests in `tests/selection.cpp`.
- [x] Expand `pex_translator` for multi-arg scalar signatures (`Int`/`Float`/`Bool`), `Float` arithmetic/comparisons (`FLOAT_MINIMUM`), `NOT`/`CMP_EQ`, forward `JMPT`/`JMPF`, and `IDIV`/`IMOD` (verified negative/zero/INT_MIN guards) and update `docs/compatibility/opcodes.md` (22 opcodes).
- [x] Run `just fmt` and `just check` on all standalone translator/selector tests.
- [x] Wire general selection in `src/plugin/skse_entry.cpp`, `src/runtime/guest_call.*`, and `src/plugin/openpapyrus_abi.h`, deploy to MO2, and verify `G08` in Skyrim (`G08Math.WeightedSum = 10.0`, `SafeDiv(42, 0) = 0`, `SafeDiv(INT_MIN, -1) = INT_MIN`, `G08Math.Compute(5) = 15`, `G08Alt.Compute(5) = 205`, fallback `G08Math.IsCloseOrEven`).
- [x] Update [Phase E table](../../../docs/research/phase-e/README.md) and this record.

## Decisions and handoff

- Open questions: none.
- User decision, date and exact scope authorized: User authorized Track C + plugin wiring on 2026-12-16.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy`, and `git diff --check docs/ .agents/` passed. In Skyrim, general non-`Probe` scripts (`G08Math`, `G08Alt`) translated with distinct bytecode hashes and returned exact results while early-return `IsCloseOrEven` fell back to OpenPapyrus.
- Outcome and completion date: Passed G08 on 2026-12-16.
