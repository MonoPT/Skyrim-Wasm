# Heavy-modlist in-game test (2026-12-18)

## Environment

- **Game:** Skyrim Special Edition AE `1.6.1170`
- **SKSE:** `2.2.6`
- **OpenPapyrus:** AE `1.1.0` (pinned SHA-256)
- **Plugins:** `1,512` total (`1,302` light, `210` regular)

> Note: An earlier run with `OpenPapyrus.dll v1.0.2` correctly skipped hook installation (`SHA-256 mismatch`). Both crash logs prior to updating OpenPapyrus (`21:01:36` `BSAudioManagerThread` and `21:08:14` `skse64_1_6_1170.dll+005D626` autosave) occurred with Skyrim-Wasm inactive.

## Translation and runtime progression

| Run | Log lines | Translated (`sync` / `resumable`) | Skips | Wasmtime validation errors | Runtime errors | Crash |
| --- | ---: | --- | ---: | ---: | ---: | --- |
| Baseline heavy run | 3,549 | 444 (`115` / `329`) | 8 | 0 | 110 (`92x read_member_i32`) | Freeze/exit (no crash log) |
| After `EmitRead`/member/`PROPGET` fixes | 3,029 | 453 (`120` / `333`) | 2 | 0 | 15 (`5x .value`, `0x read_member_i32`) | No |
| After `GlobalVariable.value` & `RETURN` literal fixes | 3,241 | 454 (`114` / `340`) | **0** | 0 | **14** | No |

## Remaining runtime errors (latest run)

- `7x` `call_native_method failed`
- `3x` `VM DispatchCall failed` (`fwwidgetcontroller.updateConfig`, `nwsKar_Monitor.CheckFollower`, `MM_IntimacyScript.EnsureOStimEventRegistered`)
- `1x` `array_create failed` (`elem_raw_type=1 length=10 ok=0` — `Object[]` allocated with empty class name `""`)
- `1x` `array_set_str failed`
- `1x` `call_native_method_str failed`
- `1x` `prop_set failed`

## Verification

- Offline checks: `just fmt` and `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests).
- Related task records:
  - [G08-last-19-skips.md](../../.agents/tasks/completed/G08-last-19-skips.md)
  - [G08-heavy-modlist-fixes.md](../../.agents/tasks/completed/G08-heavy-modlist-fixes.md)
  - [G08-heavy-modlist-round2.md](../../.agents/tasks/completed/G08-heavy-modlist-round2.md)
