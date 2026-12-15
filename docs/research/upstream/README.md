# OpenPapyrus investigation · I0 source map

14 December 2026 · [Main proposal](../../proposals/README.md)

**Start with a nested call to one self-authored Papyrus function.** The source already has a path for a function to complete immediately and return a value to the original caller. Test that path before introducing WebAssembly. The proposed interception point below is a hypothesis. No plugin was built, installed or run.

## OpenPapyrus 1.1.0

**Current baseline.** The user accepts the original AE 1.1.0 mod as working. On 15 December 2026 we compared [1.0.3 with upstream main at d924221](https://github.com/Nightfallstorm/OpenPapyrus/compare/bb07e5edb11b14f80747507031795a79e7e019ae...d924221484483ff0c2b70174f8f067041fedc48a). The build declares 1.1.0. This review covers source only. The I0 map below describes the tested 1.0.2.0 baseline.

### Nested script calls

The [dispatch code](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/VirtualMachine.cpp#L2469-L2529) changed around the call site. The new [CompatibilityHelper](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/Compatibility/CompatibilityHelper.cpp) excludes non-native functions. ScriptFunction.cpp and CodeTasklet.cpp are unchanged since 1.0.2. The VM still validates the signature, pushes the frame and handles an immediate `kCompleted` through `AttemptFunctionReturn`. The normal nested tasklet path returns `kSetupForVM`.

`PhaseECaller.Original()` returns the literal 7 without native calls. Keep the existing D10–D12 expectations. This fixture cannot establish timing compatibility for scripts that call the engine.

### Native calls and timing

[ServeUpdateRequests](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/VirtualMachine.cpp#L3358-L3390) can now return `kFailedRetry` before invoking a native. Examples include menu polling and `Debug.SendAnimationEvent`. For listed Actor operations, the helper tracks object handles within an update. A second sensitive request for the same actor can be deferred. For example, an immediate AddSpell could otherwise run before a queued RemoveSpell takes effect.

The worker pops the frame, releases the lock and suspends the stack for retry. Future native integration should let OpenPapyrus schedule the call. Record the update, object identity, attempted dispatch, actual native execution and final effect separately. A retry alone does not establish duplicate execution or authorize replaying a guest.

### Binary and cleanup checks

[VirtualMachine.h](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/VirtualMachine.h#L390-L400) adds a helper member. Verify any layout assumptions and the compiled call target against the matching binary and symbols. [Script release](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/VirtualMachine.cpp#L260-L299) holds a copy while releasing properties and looks up the live entry again. [Object and array cleanup](https://github.com/Nightfallstorm/OpenPapyrus/blob/d924221484483ff0c2b70174f8f067041fedc48a/src/engine/BSScript/Internal/VirtualMachine.cpp#L1980-L2025) holds references while clearing values. Keep object lifetimes under VM control and test Skyrim-Wasm persistence separately in G06.

## Historical revisions examined

- [Nightfallstorm/OpenPapyrus (engine)](https://github.com/Nightfallstorm/OpenPapyrus/tree/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2) `15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2`
- [alandtse/CommonLibSSE-NG (ng)](https://github.com/alandtse/CommonLibSSE-NG/tree/ea5d53a6422ac604d8dbfaf245c09775ea8a9445) `ea5d53a6422ac604d8dbfaf245c09775ea8a9445`
- [CharmedBaryon/CommonLibSSE-NG (comparison)](https://github.com/CharmedBaryon/CommonLibSSE-NG/tree/b93280e832f263dbef44e44cbe2936622a02f91a) `b93280e832f263dbef44e44cbe2936622a02f91a`
- [ianpatt/skse64 (current checkout)](https://github.com/ianpatt/skse64/tree/25b72352adb6543fa6d0bd3795780672b2e238e0) `25b72352adb6543fa6d0bd3795780672b2e238e0`
- [ianpatt/skse64 (v2.0.20)](https://github.com/ianpatt/skse64/tree/0d6c91dc84f1d384da113bec9e298867a5c86ce1) `0d6c91dc84f1d384da113bec9e298867a5c86ce1`

These are local shallow clones. The links below use their exact commits. The project did not import upstream code.

## First build candidate

Historical build notes follow. The [current integration plan](../../proposals/integration.md) requires the shipped AE DLL.

Try Skyrim SE 1.5.97 with SKSE 2.0.20 if that executable is available. The [SKSE tag](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64_common/skse_version.h#L42-L43) names that pairing. The [current SKSE checkout](https://github.com/ianpatt/skse64/blob/25b72352adb6543fa6d0bd3795780672b2e238e0/skse64_common/skse_version.h#L65-L66) targets 1.7.104 with SKSE 2.3.1. Do not mix them. OpenPapyrus cites [1.5.97 as its source reference](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/README.md#L3-L18). Its [constructor hook](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/hook/hooks.h#L55-L83) selects different locations by runtime. These facts alone cannot establish plugin compatibility.

**CommonLib selection matters.** OpenPapyrus calls PushFrame and PopFrame. The [CharmedBaryon Stack declaration](CommonLibSSE-NG:include/RE/S/Stack.h:64-80) lacks both methods. The [alandtse ng branch](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/include/RE/S/Stack.h#L70-L90) exposes both and the [upstream Linux guide](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/linux-cross-compile/README.md#L1-L5) points to this fork. The first build attempt used the pinned alandtse checkout. Matching declarations are only a preliminary check.

The [CMake entry point](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/CMakeLists.txt#L1-L11) requires CMake 3.22 or later and local-env.cmake. Copy the [template](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/local-env-TEMPLATE.cmake#L1-L20) locally and set CLIB_PATH, LLVM MinGW, Windows SDK and CRT via xwin, and vcpkg. Keep local paths out of Git. Preserve the [dependency baseline](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/vcpkg.json#L1-L18). The [SE debug preset](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/CMakePresets.json#L117-L165) uses Ninja and clang-cl. For a prepared Linux host, the intended commands from OpenPapyrus are

```sh
cmake --preset build-debug-linux-se
cmake --build build/debug-linux-flatrim
```

This Linux x86-64 workspace returned “cmake: command not found” on preset discovery. clang-cl, xwin and vcpkg were also absent from PATH. Configuration, linking and game launch remain unverified. A cross-build still requires a separate game session to validate the plugin.

## Where one call goes

1. [SKSEPluginLoad](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/main.cpp#L31-L52) installs constructor hooks. [USE_REFERENCE_VM](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/hook/hooks.h#L1-L19) defaults to false. Trace src/engine for the active implementation. Keep src/reference unchanged for comparison.
2. The [linker](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/LinkerProcessor.cpp#L948-L963) packs instructions and constructs Internal::ScriptFunction. [HandleCALL](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L1139-L1170) records the call instruction position and sends a query to AttemptFunctionCall. It treats running, complete and stalled calls differently.
3. [AttemptFunctionCall](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2425-L2519) resolves the target, checks thread eligibility and pushes a frame before calling the function. [CommonLib Stack::PushFrame](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/src/RE/S/Stack.cpp#L47-L75) checks argument capacity, allocates a frame, reports profiling information and initializes it. A failed initialization pops the frame. Intercepting earlier would take responsibility for these steps.
4. [ScriptFunction::Call](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/ScriptFunction.cpp#L74-L86) rejects a missing stack or empty frame list. A call from a tasklet (a unit of VM work) normally returns kSetupForVM. Other calls start script execution and report progress or retry. A test initiated from outside the VM can exercise a different branch from a nested script call.
5. Normally [HandleRETURN](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L1171-L1187) decodes the value. [ReturnValueAndResumeCaller](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L457-L480) writes stack->returnValue. For an immediate kCompleted result, [the dispatcher](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2507-L2539) already invokes AttemptFunctionReturn. [That function](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2571-L2606) pops the completed frame on its normal return path and either continues the current tasklet, schedules its owner or finishes the stack. For kComplete, HandleCALL seeks back to the saved call and [CompleteFunctionCall](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/CodeTasklet.cpp#L480-L550) reads the destination and advances past arguments.

## First experiment after a clean launch

Use an unchanged caller that assigns the result of a zero-argument global integer function to a local, then adds one. Give the original function a body returning 7. Record the caller's result of 8 with upstream alone.

Verify whether a hook in the shipped DLL can preserve stack validation and intercept before kSetupForVM in ScriptFunction::Call. Stop if that cannot be established. Require a tasklet caller, a nested frame, and the exact fixture type, state, name and signature. The [function metadata](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/ScriptFunction.cpp#L29-L59) helps distinguish unrelated calls. Write a typed integer 41 to the stack return slot and report kCompleted. Leave frame removal and destination assignment to the VM. Manually popping or calling AttemptFunctionReturn here risks processing the same return twice.

| Check | Expected observation |
| --- | --- |
| Selected caller | 42, then the instruction after the call runs once |
| Same function name on a different type | Original result, no interception |
| Repeated calls | Frame depth returns to its prior value each time |
| End of caller | Stack finishes, no duplicate callback or new VM errors |
| Probe removed | Original caller returns 8 again |

Record the stack ID, frame depth, thread, call result, return slot and caller destination. A log from inside the probe alone cannot show successful delivery. If the branch is never reached, trace the resolved function and thread first. Do not substitute a native registration and claim transparent interception.

## Scheduling and persistence risks

- **Worker stalls.** [WorkerLoop](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/Tasklet/TaskletManager.cpp#L53-L81) runs tasklets on pool threads. [RunNativeOnUpdateThread](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L3332-L3365) submits a request and waits. If submission fails, the dispatcher pops and queues the call. A worker waiting here is occupied. Measure independent progress during a latent wait before claiming non-blocking behavior. See also the [skyrim-rs VM threading and save/load notes](skyrim-rs.md) (design reference only; MPL-2.0 Exhibit B).
- **Late results.** [SetWaitingForLatent](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L2241-L2270) registers the stack. [ReturnFromLatent](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L1421-L1461) checks running and waiting maps, removes the waiting entry and returns the value. [CommonLib's wrapper](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/include/RE/N/NativeLatentFunction.h#L97-L110) forwards the result. This does not prove arbitrary worker threads can safely resume the VM. Test duplicate completion, cancellation and completion after reload. A reused stack ID alone cannot distinguish sessions.
- **Save boundaries.** [SaveGame and LoadGame](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L1863-L1903) guard tasklet execution and delegate serialization to the original game. [PrepareForSave](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/src/engine/BSScript/Internal/VirtualMachine.cpp#L3309-L3324) moves suspended stacks back into game queues. A custom guest continuation has no demonstrated representation in those queues. Never assume a process pointer or a suspended runtime fiber can be restored.
- **SKSE callback order.** In 2.0.20, [load messages](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/Hooks_SaveLoad.cpp#L49-L51) surround the game load attempt. [Global data hooks](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/Hooks_Papyrus.cpp#L302-L321) call internal routines before SKSE serialization. [Plugin callbacks](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/PluginAPI.h#L103-L117) include revert, save, load and handle resolution. Saving requires [a registered ID](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/Serialization.cpp#L370-L387). The [load loop](https://github.com/ianpatt/skse64/blob/0d6c91dc84f1d384da113bec9e298867a5c86ce1/skse64/Serialization.cpp#L500-L513) can call a plugin even without a matching record. Trace these callbacks alongside VM freeze, restore and first resume. Their relative order across both systems remains unverified.

## Evidence still needed

Proceed to D10 on the original AE 1.1.0 DLL. Verify the hook against matching symbols and record the loaded hash during observation. The earlier I0 results remain historical.

Separately test Wasmtime loading and cancellation in process (I3). Neither a successful scalar return nor a standalone WASM benchmark establishes latent calls, persistence, PEX equivalence or speedup. Defer a permanent backend interface until those paths have evidence.
