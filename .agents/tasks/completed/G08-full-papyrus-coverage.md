# G08 · Full Papyrus Script Coverage in WASM

- Started / last updated: 2026-12-17
- Requested outcome and acceptance criteria:
  - Support running general Papyrus scripts in WASM across three phases:
    1. Object handles (`Object` params/locals/returns/arrays/`CAST`/`CMP_EQ`/branching), `String` params/returns, and remaining 3 opcodes (`29` `PROPSET`, `34` `ARRAY_FINDELEMENT`, `35` `ARRAY_RFINDELEMENT`).
    2. General CFG relooper / block-dispatch so arbitrary `JMP`/`JMPT`/`JMPF` targets translate cleanly.
    3. Papyrus-to-Papyrus calls (`CALLMETHOD`, `CALLPARENT`, `CALLSTATIC`, scripted `PROPGET`) and general latent suspension/resumption.
  - All existing tests (`just fmt`, `just check`) plus new unit tests for every added feature pass before deploying for in-game testing.
- Established behavior to preserve:
  - Existing 33 opcodes, `G07`/`G08`/`G09`/`S6` behavior, `CommonLibSSE-NG` fast paths, and `RunDirectTask` / `RunMainThreadTask` thread safety.
- Explicit exclusions and dependencies:
  - Verified in-game on Skyrim AE `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0`.
- Relevant files and evidence:
  - `src/runtime/guest_call.h`, `src/runtime/guest_call.cpp`
  - `src/runtime/pex_translator.h`, `src/runtime/pex_translator.cpp`
  - `src/plugin/skse_entry.cpp`
  - `tests/translator.cpp`
  - `docs/compatibility/opcodes.md`

## Work

- [x] Phase 1: `String` params/returns, opcodes `29`/`34`/`35`, and `Object` handles
- [x] Phase 2: General CFG relooper for arbitrary `JMP`/`JMPT`/`JMPF`
- [x] Phase 3: Papyrus-to-Papyrus calls & general latent suspension/resumption
- [x] Verify (`just fmt`, `just check`, `just dist`, `just deploy`) and test in-game

## Decisions and handoff

- User requested (2026-12-17): Implement all 3 parts and deploy for in-game testing.

## Completion

- Checks, results and limitations:
  - `just fmt` + `just check`: `clang-tidy` passed on 5 files, 3/3 C++ tests passed (`selection-tests/selector`, `replay/smoke`, `translator-tests/translator` including `TestStringParamsAndReturn`, `TestObjectHandlesCastPropSetAndArrayFind`, `TestUnstructuredCfgRelooper`, and `TestResumableSuspendAndResume`), 17/17 Python tests passed.
  - `just dist` + `just deploy`: built `Skyrim-Wasm.dll` and deployed to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins`.
  - In-game verification (`skyrimwasm.log`, 219 lines): **31** functions translated and ran (**10** sync + **21** resumable) with **0** runtime errors, traps, or aborted stacks (`dialogueswapgovernmentaliasesscript.TestForSwap` `None`-receiver call handled cleanly).
  - Limitation: **19** functions still skipped (15 `invalid instruction operands`, 2 `unsupported resumable call`, 1 `invalid CAST to string`, 1 non-native `CALLPARENT` `OnGameReload`).
- Outcome and completion date: Completed 2026-12-17.
