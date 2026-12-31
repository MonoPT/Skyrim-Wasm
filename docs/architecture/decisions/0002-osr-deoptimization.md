# 0002 Single-stack OSR deoptimization for suspending Papyrus calls

Accepted 2026-12-31 by the user.

## Context and evidence

When a Wasm-translated Papyrus function encountered a call that could not run synchronously on a tasklet thread (such as a Papyrus script call, latent native call, non-auto property getter, or main-thread-only native), the previous `G08/Resumable` path suspended the caller stack with `EnterWaitingOnLatent` and dispatched the callee on a second VM stack via `IVirtualMachine::DispatchMethodCall1` / `DispatchStaticCall` / `GetPropertyValue` using a custom `ResumableCallbackFunctor` (`IStackCallbackFunctor`).

In-game Save/Load testing on Skyrim SE 1.6.1170 with OpenPapyrus 1.1.4 revealed a structural incompatibility:

- OpenPapyrus delegates `SaveGame` to vanilla `SkyrimSE.exe` (`vendor/openpapyrus/src/engine/BSScript/Internal/VirtualMachine.cpp:1873`), which rejects custom `IStackCallbackFunctor` implementations returning `CanSave() == false`.
- Every save logged 25–29 `error: Attempting to save callback that cannot be saved` errors in `Papyrus.0.log`, dropped the callbacks, and risked stranding parent stacks in `waitingLatentReturns` on reload.
- Split-stack dispatch also required an `OnInit` `initialized` toggle workaround to avoid deadlocking child calls during object initialization, and could not natively dispatch `CALLPARENT` without recursing into overriding child methods.

Inspection of the pinned OpenPapyrus 1.1.4 runtime confirmed that native single-stack handoff is directly supported:

- `VirtualMachine.cpp:2527` allocates the callee `StackFrame`, writes parameters, calls `ScriptFunction::InsertLocals(frame)` (initializing all local slots with their declared `TypeInfo`), sets `instructionPointer = 0` and `instructionsValid = true`, and then calls `ScriptFunction::Call`.
- `ScriptFunction.cpp:74-85` does not overwrite `instructionPointer` or local variables; when called from a tasklet, it returns `CallResult::kSetupForVM`.
- `CodeTasklet.cpp:1152-1157` and `1899-1934` (`SetupFromStack`) immediately seek `reader` to `topFrame->instructionPointer` and execute from that exact packed bit offset on the same `BSScript::Stack`.

## Options and decision

1. **OSR (On-Stack Replacement) deoptimization to the native Papyrus stack (chosen):** Run Step 0 of an eligible function synchronously in Wasm inside `HookedScriptFunctionCall`. If it returns early (`status == 0`), complete the frame immediately. If it reaches a suspending call (`status == 1`), materialize all live Wasm local slots back into the real `RE::BSScript::StackFrame` (preserving declared `TypeInfo` for `Object` and typed `None` for `Array`), set `re_frame->instructionPointer` to the suspending instruction's exact packed bit offset (`ResumablePlan::step_bit_offsets[suspend_ip]`), and delegate to OpenPapyrus's original `ScriptFunction::Call` on the same single `BSScript::Stack`. Skip caching functions whose instruction 0 already suspends (`first_step_suspends`).
2. **Intercept SaveGame and drain/abort active resumable stacks:** Would still require split-stack dispatch, `ResumableCallbackFunctor`, and the `OnInit` workaround, and would distort or drop script state at save time.
3. **Custom co-save serialization of suspended Wasm frames:** High complexity and tight coupling to vanilla `.ess` stack serialization; still leaves a custom `IStackCallbackFunctor` in vanilla's save path.

The user chose Option 1 (OSR deoptimization).

## Consequences

- **100% save-agnostic `.ess` files:** No `IStackCallbackFunctor`s, no split VM stacks, and no `OnInit` initialization hacks exist in the G08 path. Vanilla `SaveGame` serializes native `BSScript::Stack` frames unchanged (`0` callback save errors verified in `Papyrus.0.log`).
- **Native `CALLPARENT` and full VM semantics:** Non-sync `CALLPARENT` is safe again because OpenPapyrus executes the suspending instruction natively on the real frame.
- **Zero wasted Wasmtime invocations on immediate-suspend functions:** Functions whose first instruction suspends (`first_step_suspends == true`) bypass Wasm caching and run directly in OpenPapyrus.
- **Scope:** `G04`/`G05` (`Probe.Latent*`) and `G06` (`Probe.Durable*`) keep their existing async/co-save probe paths unchanged. Pure scalar/sync functions continue running 100% in Wasm with no overhead.
- **Trade-off:** Once a function OSR-deoptimizes at a suspending call, the remainder of that single invocation runs in OpenPapyrus's interpreter rather than re-entering Wasm after the call returns. Functions that return before any suspending call (fast paths/guards) or contain only sync/scalar work still complete 100% in Wasm.
