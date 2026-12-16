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

- [x] **Phase 1 (Parallel-safe, read-only):** Audited OpenPapyrus AE 1.1.0 `OpenPapyrus.dll` / `.pdb` (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
  - **Clean hook boundary:** `ScriptFunction::Call` (`0x00063b90`, vtable `+0x78`) is called from `AttemptFunctionCall` (`0x000826b0` @ `0x000835ea`) with **zero VM locks held**. Returning `kInProgress (2)` pauses the stack in `CodeTasklet::HandleCALL` without holding VM locks.
  - **Key RVAs & offsets:** `IsWaitingOnLatent` (`0x00078c90`), `ReturnFromLatent` (`0x00078e70`), `AttemptFunctionReturn` (`0x000797e0`), `SuspendStack` (`0x00083f60`), `AttemptStackResume` (`0x00084c60`), `SaveGame` (`0x0007ddc0`), `LoadGame` (`0x0007e180`), `DropAllRunningData` (`0x0007e520`). `Stack`: `frames +0x58`, `top +0x60`, `state +0x68`, `freezeState +0x6c`, `returnValue +0x70`, `stackID +0x80`, `owningTasklet +0x88`. `VM`: `runningStacksLock +0x9318`, `allRunningStacks +0x9320`, `waitingLatentReturns +0x9350`, `TaskletManager +0x9518`, `SuspendedStackManager +0x9650`.
  - **Gap/risk to resolve before Phase 2:** `SetWaitingForLatent` is **not present** in `OpenPapyrus.dll` (`ReturnFromLatent` requires `stackID` in `waitingLatentReturns` at `VM+0x9350`, or calling `AttemptFunctionReturn(vm, stack, true, false)` under `runningStacksLock` at `VM+0x9318`). `DropAllRunningData` / `LoadGame` must invalidate a session/epoch token to prevent `stackID` reuse races, and `SaveGame` does not represent in-flight external continuations (handled in `S4-G06`).
- [x] Review findings; confirm the Phase 2 resume mechanism (`AttemptFunctionReturn` under `runningStacksLock` at `VM+0x9318` + `LoadGame` / `DropAllRunningData` epoch hooks).
- [x] **Phase 2 (Serialize with Track A):** Move task to `ongoing/`, implement async Wasmtime host imports (`PreparedGuest::invokeWithHost`: `host_native_read` via `SKSETaskInterface::AddTask` + `host_wait_ms`), generation-tagged wake/cancel state machine, and verified OpenPapyrus suspend/resume + `LoadGame` / `DropAllRunningData` hooks.
- [x] Build, add focused standalone unit tests (`TestHostCallbacks` in `tests/translator.cpp`), and run `just check`.
- [x] Deploy and verify G04 in Skyrim: `skyrimwasm.log` recorded `G04 suspended Probe.LatentRead(16) (stackID=2674, epoch=4, vm_thread=21388)`, `G04 native_read on game thread=4672 (main=4672, ok=1)`, `G04 resumed Probe.LatentRead(16) -> 116 (stackID=2674, thread=21744)`; `Papyrus.0.log` recorded `[G04] RETURN LatentRead(16) value=116 expected=116` and `[G04] CONCURRENT_TASK_OK`. `DropAllRunningData` (`epoch=3`) and `LoadGame` (`epoch=4`) verified on save load.
- [x] Verified G05 live mid-wait reload cancellation in Skyrim: `Probe.LatentCancel(16)` (`stackID=2823`, 15 s wait) was interrupted by `PreLoadGame`; `AbortAsyncContext` aborted the stack cleanly before `Freeze`, the worker trapped on `wait_ms cancelled` and drained, and `DropAllRunningData` / `LoadGame` / `PostLoadGame` completed (`VM is thawing...`).
- [x] Updated [Phase E table](../../../docs/research/phase-e/README.md) and closed this task record.

## Decisions and handoff

- **User decision (2026-12-16):** Approved implementing both Part 1 (`AbortAsyncContext` via `AttemptFunctionReturn(..., false, false)` + draining active workers on `PreLoadGame` / `NewGame` / worker error) and Part 2 (`stack->state = 2` while suspended).
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `just fmt`, `just check` (3/3 C++ tests, 17/17 Python tests), `just dist`, `just deploy`, and `git diff --check docs/ .agents/` passed. In Skyrim, both `G04` (`Probe.LatentRead(16) -> 116` with concurrent `OnUpdate`) and `G05` (`Probe.LatentCancel(16)` interrupted mid-wait by `PreLoadGame` -> clean `VM is thawing...`) passed.
- Outcome and completion date: Passed G04 and G05 on 2026-12-16.
