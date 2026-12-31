# Replace split-stack resumable dispatch with single-stack OSR deoptimization

- Started / last updated: 2026-12-31
- Completed: 2026-12-31
- Requested outcome and acceptance criteria:
  - Replace the split-stack `ResumableCallbackFunctor` / `DispatchResumableCall` execution path in `src/plugin/skse_entry.cpp` with On-Stack Replacement (OSR) deoptimization to the single native Papyrus `BSScript::Stack`.
  - Eliminate all `error: Attempting to save callback that cannot be saved` errors during SaveGame and prevent parent stacks from stranding in `waitingLatentReturns` on reload.
  - Preserve 100% fast-path Wasm execution for pure scalar/sync functions and early-return paths of OSR functions, while skipping functions whose first instruction already suspends (`first_step_suspends`).
  - Keep `G04`/`G05` (`Probe.Latent*`) and `G06` (`Probe.Durable*`) unchanged.
  - Add OSR regression tests in `tests/translator.cpp`, verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, deploy to MO2 (`C:\Modding\MO2\mods\Skyrim WASM`), and verify Save + Load in-game.
- Established behavior to preserve:
  - Pure scalar/sync Wasm functions (`TranslateRustScalar`) run identically with no performance regression.
  - Preserved `TypeInfo` on all `Object` and `Array` writes (`SetObjectWithType` and `RE::BSScript::Variable(slot_type)` for typed `None` arrays).
  - Offline `TranslateRustResumable` remains general and preserves `step_bit_offsets` and `first_step_suspends`.
- Relevant files and evidence:
  - `src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp` (`ResumablePlan`, `CompileRustProgram`, `TranslateRustResumable`)
  - `src/plugin/skse_entry.cpp` (`TranslatedEntry`, `GetOrTranslateEntry`, `G08OsrSuspendCallback`, `WriteG08ReturnValue`, `MaterializeOsrFrame`, `HookedScriptFunctionCall`)
  - `src/plugin/batch_validation.inl` (`CompileBatchFixture`)
  - `tests/translator.cpp` (`TestPropertyFilterRouting`, `TestOsrDeoptimizationMetadataAndSnapshot`)
  - `vendor/openpapyrus/src/engine/BSScript/Internal/VirtualMachine.cpp:2527`, `ScriptFunction.cpp:74-85`, `CodeTasklet.cpp:1152-1157,1899-1934`

## Work

- [x] Verify OpenPapyrus 1.1.4 OSR handoff contract (`PushFrame`, `InsertLocals`, `ScriptFunction::Call`, `CodeTasklet::SetupFromStack`)
- [x] Expose `step_bit_offsets` and `first_step_suspends` in `ResumablePlan` and re-enable non-sync `CALLPARENT` for OSR
- [x] Replace split-stack resumable dispatch with OSR deoptimization in `src/plugin/skse_entry.cpp`
- [x] Add OSR regression tests in `tests/translator.cpp`
- [x] Run `just fmt`, `just check`, `just dist`, `skse-loader-test`, and `just deploy`
- [x] Verify Save + Load, MCM menus, and logs in Skyrim SE 1.6.1170 + OpenPapyrus 1.1.4

## Decisions and handoff

- Design 1 (OSR deoptimization to native single `BSScript::Stack`) approved by user over save-hook or custom callback serialization workarounds.
- Non-sync `CALLPARENT` is safe again under OSR because OpenPapyrus executes `CALLPARENT` natively on the real `StackFrame`.

## Completion

- `just fmt`: passed.
- `just check`: passed (clang-tidy, Rust unit/integration/opcode-conformance tests, all 6 C++ suites including `TestOsrDeoptimizationMetadataAndSnapshot`, 53 Python tests).
- `just dist`: passed (`dist/SKSE/Plugins/Skyrim-Wasm.dll` built cleanly).
- `build/bin/skse-loader-test.exe dist/SKSE/Plugins/Skyrim-Wasm.dll`: passed (`SKSE loader checks passed`).
- `just deploy`: deployed to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.
- In-game Skyrim SE 1.6.1170 + OpenPapyrus 1.1.4 verification (`2026-12-31 13:45–13:46`):
  - `skyrimwasm.log`: 0 aborts, 0 OSR materialization failures, 0 native_sync failures; all 5 benchmarks passed; `SaveGame` and `LoadGame` / `PostLoadGame` completed cleanly with OSR functions continuing to run after reload.
  - `Papyrus.0.log`: **0** `Attempting to save callback that cannot be saved` errors during `Saving game...`, **0** `received incompatible args`, **0** `Mismatched types`, all 6 MCM mods registered and opened cleanly.
  - Note: a separate exit crash occurred on game shutdown inside `SkyrimSE.exe` Scaleform teardown (`RE::GSysAllocPaged::ShutdownHeapEngine`, `crash-2026-12-31-13-46-08.log`) with neither `Skyrim-Wasm.dll` nor `OpenPapyrus.dll` on the stack.
