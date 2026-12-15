# S3 / G04–G05 · Native read, latent round trip, and reload cancellation

- **Priority:** P2 (highest architectural risk; closes Proposal M0 Feasibility, S3, I2, and Phase E G04–G05)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Prove one non-blocking native read and one real latent call (for example `Utility.Wait`) triggered from a WASM guest called by Papyrus on OpenPapyrus AE 1.1.0 (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`).
  - Record owner thread, return slot, and confirm **exactly one completion** per invocation while a second independent Papyrus task makes progress during the latent wait (never blocking a VM worker thread).
  - Verify clean cancellation (`G05`) across VM updates and load/reset transitions; capture stalled threads and lock ownership on timeout.
  - Decide whether binary hooking `OpenPapyrus.dll` ([ADR 0001](../../../docs/architecture/decisions/0001-original-openpapyrus.md)) can safely drive async suspension and resumption.
- **Established behavior to preserve:**
  - OpenPapyrus remains VM/stack/lock owner; never call thread-affine engine natives from unauthorized worker threads or hold VM locks across suspension.
  - Generation-tag invocation IDs so duplicate, late, or post-reload completions cannot resume a stale stack.
  - Existing D10–D12 and G07 synchronous paths stay intact and verified.
- **Explicit exclusions and dependencies:**
  - Prerequisites: Done (`G01–G03`). Can run after or in parallel (Phase 1) with `G09`.
  - Unblocks: `S4-G06` (durable save/reload) and `S8` (Rust author SDK).
  - Excludes save/reload continuation persistence (`S4-G06`), general PEX lowering (`S9-G08`), and multi-plugin provider ABI (`G10`).
  - **Explicit stop condition:** If binary hooking `OpenPapyrus.dll` (ADR 0001) cannot safely suspend/resume stacks or avoid worker deadlocks without upstream VM seams, stop immediately and report the concrete blocker and options to the user before inventing workarounds.
  - **Parallelism:**
    - **Phase 1 (Read-only PDB & upstream source audit)** — inspecting `SetWaitingForLatent`, `ReturnFromLatent`, `SuspendStack`, `AttemptStackResume`, `CompatibilityHelper`, `TaskletExecutionGuard`, and SKSE task/load messages against `OpenPapyrus.dll` / `.pdb` — can run **simultaneously with `G09`, `S9-G08`, and `doc-status-cleanup`**.
    - **Phase 2 (Plugin implementation & Skyrim runs)** must **serialize** `src/plugin/skse_entry.cpp` edits and MO2 game launches with other Track A tasks (`G09`, `S4-G06`). Can still run in parallel with Track C (`S9-G08` standalone compiler/tests) and Track D (`doc-status-cleanup`).
- **Relevant files and evidence:**
  - [Main proposal §6 (I2), §7.2–7.3, §8.1–8.2, §11 (S3)](../../../docs/proposals/README.md)
  - [OpenPapyrus source map](../../../docs/research/upstream/README.md#scheduling-and-persistence-risks)
  - [skyrim-rs threading/latent notes](../../../docs/research/upstream/skyrim-rs.md#papyrus-vm-threading-and-latent-calls) (behavioral reference only; MPL-2.0 Exhibit B — never copy code)
  - `src/plugin/openpapyrus_abi.h`, `src/plugin/skse_entry.cpp`, `src/runtime/guest_call.*`

## Work

- [ ] **Phase 1 (Parallel-safe, read-only):** Audit OpenPapyrus AE 1.1.0 `OpenPapyrus.dll` / `.pdb` and pinned upstream source for stack suspension, latent wait/return (`SetWaitingForLatent`, `ReturnFromLatent`), `CompatibilityHelper` retry rules, VM lock boundaries, and SKSE game-thread task scheduling. Record verified RVAs/signatures before touching plugin code.
- [ ] Review findings; if binary hooking cannot safely perform suspend/resume without upstream VM changes, stop and report options to the user per the stop condition.
- [ ] **Phase 2 (Serialize with Track A):** Move task to `ongoing/`, implement async Wasmtime host imports (native read + latent wait), generation-tagged wake/cancel state machine, and the verified OpenPapyrus suspend/resume hooks.
- [ ] Build, add focused standalone unit tests for invocation generation/cancellation state transitions, and run `just check`.
- [ ] Deploy and verify G04 + G05 in Skyrim: capture native read parity, `Utility.Wait` latent round trip with concurrent Papyrus task progress, exact single completion, and cancellation during load/reset.
- [ ] Update [Phase E table](../../../docs/research/phase-e/README.md), `docs/research/upstream/README.md`, and this task record.

## Decisions and handoff

- Open questions: Verify during Phase 1 whether OpenPapyrus AE 1.1.0 exposes clean hookable boundaries for external stack suspension and cancellation.
- User decision, date and exact scope authorized: pending start.
- Progress, blockers, remaining work and next action: Phase 1 audit can run right now alongside `G09-in-game-benchmark.md`.

## Completion

- Checks, results and limitations:
- Outcome and completion date:
