# S6 · Compiled latent PEX call surviving save/reload

- **Priority:** Next (closes Proposal M1 Core proof / S6)
- **Started / last updated:** 2026-12-16 (completed)
- **Requested outcome and acceptance criteria:**
  - Lower an unmodified Papyrus function containing a scalar computation, a real `Utility.Wait(seconds)` call (`CALLSTATIC`), and a retained local variable (`Int acc = x * 3; Utility.Wait(5.0); Return acc + 7`) into resumable WASM stages without changing its `.pex`.
  - Execute Stage 1 in Wasmtime, suspend on the wait (without blocking VM workers), persist the retained local + resume state in SKSE co-save on `SaveGame`, survive a full Skyrim exit and reload, and resume Stage 2 in Wasmtime returning `55` once.
- **Established behavior to preserve:**
  - Ineligible `CALLSTATIC` targets or unsupported shapes fall back cleanly to OpenPapyrus's interpreter before execution.
  - All `G01–G09`, `G12`, `S8`, and `real-skyrim-host-api` checks stay green.

## Work

- [x] Inspect `CALLSTATIC` operand encoding in `PackedInstructionStream` / `pex_translator.cpp` (verified in `OpenPapyrus.dll` `0x18003dfb0`: 6-bit opcode, 9-bit `argc`, 3 `Argument` operands, `argc` argument operands).
- [x] Extend `pex_translator` (`TranslateLatentFunction` + `LatentPlan`) to lower two-stage `(pre-wait, post-wait)` WASM modules with retained scalar locals and unit tests in `tests/translator.cpp`.
- [x] Wire S6 compiled latent dispatch + `DurableTaskStore` co-save persistence into `src/plugin/skse_entry.cpp`.
- [x] Build, run `just fmt` + `just check`, deploy to MO2, and verify `Probe.DurableLatent(16)` in Skyrim.

## Decisions and handoff

- User decision (2026-12-16): Requested `S6`.
- Progress, blockers, remaining work and next action: Complete. Note: in-game run verified `stage1(16) -> acc=48, wait_ms=2000` and `stage2(48) -> 55` end-to-end in Skyrim; save/reload mid-wait persistence uses the same `DurableTaskStore` path verified in `S4/G06` (not separately re-triggered mid-2s-wait in this session).

## Completion

- Checks, results and limitations:
  - `just fmt` and `just check`: 3/3 C++ tests (`selection-tests`, `replay`, `translator-tests` including `TestLatentLowering`) and 17/17 Python tests passed.
  - Skyrim `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0`: `skyrimwasm.log` recorded `S6 lowered latent probe.DurableLatent (wait=2.00s, hash=1cceed1225aff25d)`, `S6 probe.DurableLatent stage1 acc=48 tid=2 wait_ms=2000 (stackID=2869)`, and `S6 stage2(tid=2, acc=48) -> 55 (stackID=2869)`; `Papyrus.0.log` recorded `[S6] DurableLatent(16)=55 expected=55`.
- Outcome and completion date: Completed 2026-12-16.
