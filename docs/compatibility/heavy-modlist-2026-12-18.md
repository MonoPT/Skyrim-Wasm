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
| After `GlobalVariable.value` & `RETURN` literal fixes | 3,241 | 454 (`114` / `340`) | **0** | 0 | 14 | No |
| After `None` receiver, `Form[]`, `GetPropertyValue` & `kPropSet` fixes | 2,965 | 456 (`123` / `333`) | **0** | 0 | **0** | No |

## Remaining runtime errors (latest run)

None. Two non-fatal Papyrus conditions were logged and handled without aborting:

- `1x` `prop_set ignored on None obj_handle=0 prop=value`
- `1x` `native_sync missing method (ccBGSSSE001_BYOHBuildingObject.AddForm, rk=3, mem=33, args=1) -> returning None`

> Note: `array_set_str ignored` entries from `jewelrylimiterrefscript.SaveFilePaths` (handles `-37`/`-40`, `size=0`) are also handled as no-ops without aborting, matching Papyrus.

## Verification

- Offline checks: `just fmt` and `just check` passed (`clang-tidy` clean on user code, `3/3` C++ tests, `17/17` Python tests).
- Related task records:
  - [G08-last-19-skips.md](../../.agents/tasks/completed/G08-last-19-skips.md)
  - [G08-heavy-modlist-fixes.md](../../.agents/tasks/completed/G08-heavy-modlist-fixes.md)
  - [G08-heavy-modlist-round2.md](../../.agents/tasks/completed/G08-heavy-modlist-round2.md)
  - [G08-heavy-modlist-round3.md](../../.agents/tasks/completed/G08-heavy-modlist-round3.md)
