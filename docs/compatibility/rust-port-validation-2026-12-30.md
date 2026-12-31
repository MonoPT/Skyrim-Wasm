# Batch 2.5 in-game Rust port validation (30 December 2026)

This report records the first live Skyrim validation of the shared Rust compiler (`papyrus-ir`, `papyrus-wasm`, `skyrim-ffi`) on Windows x64, running on the existing C++ Wasmtime C-API host (`src/runtime/guest_call.cpp`, Wasmtime 48.0.11). The standalone Rust-owned Wasmtime runtime (`crates/wasm-runtime`) is not yet integrated into the SKSE plugin and remains verified offline only.

## Environment and verified artifacts

| Component | Version / Digest |
| --- | --- |
| Game | Skyrim Special Edition AE 1.6.1170 (Steam) |
| SKSE | 2.2.6 |
| OpenPapyrus fork | 1.1.4.0 x64 (`5a3e87b819a90a8c75c8a7222384904e63e5b0f5d4b655573d6d037b4451eebf`) |
| Validation plugin (`rust-validation-plugin`) | Run 1: `5d7f87ea…`, Run 2: `803fe2a661c8fd2dbad828cce06d59d9d44f60e41a04662b15336a80a88de1ad` |
| Wasmtime C API | 48.0.11 (`54975813f53efd4d9ea744be207a4fb35af7e84ac521e8ef89017a72f3a74f1e`) |
| Test quest | `PhaseEBaselineManual.esp` (`fae9da43c646a5a5a13c66a135b44b8b85abd6f20fed7417ced8950830415e55`) |
| Probe INI | `tests/rust-probe/Skyrim-Wasm.ini` (`6a321c2fe7b78291785e27d5e8d180417a7a59b8f12a5ee3f649d60c3f8dcdec`) |
| Base commit | `6a049c6` on `rust-port` (with Batch 2.5 harness and Run 1 fixes) |
| Crash logs generated | **0** across both runs |

## Original Rust probe verifier

Run 2 passed the unmodified probe checker:

```text
python tools/check_rust_probe.py capture-run2/skyrimwasm.log capture-run2/Papyrus.0.log
-> Rust and caller logs agree on all three returns.
```

Verified sequence: `RustPortProbe.Run(35) -> 42`, `Run(-7) -> 0`, `Run(0) -> 7`, compiled by Rust (47 bytes) with cache hits on the second and third calls.

## Bugs found in Run 1 and fixed before Run 2

Run 1 executed cleanly with 0 crashes (`A01–A05 PASS`, `F02-RUST PASS`, `I01`/`I02` save/load clean) and uncovered three blocking defects that were fixed and re-verified in Run 2:

1. **Case-sensitive script/function matching missed all static scripts (42 checks bypassed).** Caprica writes `CALLSTATIC` script references with a lowercase initial letter (`rustPortProbe`, `batchVM`, `batchCpp`, `batchRust`), and Skyrim's `BSFixedString` table retains the first casing loaded. Switching `skse_entry.cpp` and `batch_validation.inl` to `EqualsIgnoreAsciiCase` fixed `A06`, `B01`, and all `BatchVM`/`BatchCpp`/`BatchRust` routing.
2. **Rust bridge rejected scalar member variables (`F01-RUST` fallback).** Caprica lowers `Auto` property reads/writes on `Self` (`Counter = value; Return Counter`) to direct `ArgKind::kMember` instructions rather than `PROPGET`/`PROPSET`. Added scalar member variable tags `31..=35` (`Operand::Member`) across `rust_bridge.h`, `pex_translator.cpp`, `papyrus-ir`, `skyrim-ffi`, and `papyrus-wasm`, with offline Wasmtime tests in `tests/rust_bridge.cpp`. `F01-RUST` (`BatchProperty`) passed on Rust in Run 2.
3. **`OnInit` self-reentrant resumable deadlock and missing `CALLPARENT` (`rk == 2`) handling (`F03-RUST` hung, blocking 53 checks).** Calling `DispatchMethodCall1` on `Self` while `OnInit` was still running spawned a `kNormal` child stack that OpenPapyrus stalled indefinitely on `kObjectInit` because `self->initialized == 0`. `DispatchResumableCall` also left `target` null for `rk == 2` (`CALLPARENT`). Fixed both in `skse_entry.cpp`; `F03-RUST` (`BatchReceiver`) and `G02-RUST` (`BatchParentCall`) both passed on Rust in Run 2 with zero stuck callbacks.

## Run 2 results summary

Total automated matrix (`tools/validation_report.py`): **106 checks — 86 `PASS`, 8 `FAIL`, 2 `INCONCLUSIVE`, 4 `FALLBACK`, 4 `UNSUPPORTED`, 2 `NOT TESTED` (manual save/load checks verified from logs)**.

| Category | Checks | PASS | FAIL | FALLBACK | INCONCLUSIVE | UNSUPPORTED | Notes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| A · Init, linkage & fallback | 9 | 7 | 0 | 2 | 0 | 0 | `A01–A06` and `A08-VM` `PASS`; `A08-CPP`/`A08-RUST` (`String as Int`) intentionally fell back to VM (`42`) |
| B · Original Rust probe | 1 | 1 | 0 | 0 | 0 | 0 | `check_rust_probe.py` passed (`42, 0, 7`) |
| C · Arithmetic & control flow | 24 | 23 | 1 | 0 | 0 | 0 | `C01–C06`, `C08` all `PASS` across VM/C++/Rust; `C07-RUST` `FAIL` (signed overflow comparison) |
| D · Strings | 6 | 6 | 0 | 0 | 0 | 0 | `JoinText` (`abcabcabc!`, `empty:`) `PASS` across VM/C++/Rust |
| E · Arrays | 12 | 6 | 6 | 0 | 0 | 0 | `E03` (`PassArray`) `PASS` on VM/C++/Rust; `E01`/`E02`/`E04` `Find`/`RFind` returned `-1` on both C++ and Rust |
| F · Objects & properties | 4 | 3 | 0 | 0 | 0 | 1 | `F01-RUST`, `F02-RUST`, `F03-RUST` all `PASS` on Rust; `F04` `UNSUPPORTED` |
| G · Calls & script states | 6 | 4 | 0 | 1 | 1 | 0 | `G01-RUST` (`42`), `G02-RUST` (`42`), `G04` (`END` then `BEGIN`) `PASS`; `G01-CPP` trapped (`native_sync`); `G03-RUST` fell back (`::nonevar` slot) |
| H · Latent & resumable | 4 | 0 | 1 | 1 | 1 | 1 | `H01-VM` returned `held-XX` (Skyrim case-folded `"x"` literal); `H01-CPP` trapped (`native_sync`); `H01-RUST` fell back (`::nonevar` slot); `H02` `UNSUPPORTED` |
| I · Save & reload | 3 | 0* | 0 | 0 | 0 | 1 | *`I01` & `I02` left `NOT TESTED` by parser but observed clean in `skyrimwasm.log` (`world_epoch` `3→4`, `6→7`, 0 crashes); `I03` (SW01) `UNSUPPORTED` |
| J · Warm calls & stability | 37 | 36 | 0 | 0 | 0 | 1 | `J01–J12` (`Branch(32) -> 528`) all `PASS` with cache hits across VM/C++/Rust; `J13` `UNSUPPORTED` |

## Rust vs. C++ vs. Papyrus VM findings

- **Where Rust matched Papyrus VM cleanly:** `RustPortProbe.Run`, integer/float/bool arithmetic, loops, early returns, wrapping `INT32_MAX + 1`, division/modulo by zero guards (`C08`), string concatenation & equality (`D01–D02`), array parameter/return mutation (`E03`), scalar member property read/write (`F01`), member array read/write (`F02`), local and member object method receivers (`F03`), resumable Papyrus-to-Papyrus `CALLSTATIC` (`G01-RUST`), resumable `CALLPARENT` (`G02-RUST`), and 12/12 warm cached calls (`J01–J12`).
- **Where Rust beat the C++ translator:** `G01-CPP` (`Nested`) and `H01-CPP` (`WaitLoop`) trapped with `native_sync failed (reason=fn_not_eligible)` because C++ `TranslateResumableFunction` lowered `CALLSTATIC` to synchronous native calls when `native_filter == nullptr`. Rust correctly suspended `G01-RUST` (`PASS`, returned `42`).
- **Where Rust differed from Papyrus VM (`C07-RUST`):** `Ordering(2147483647, -1)` returned `1` on VM and C++, and `0` on Rust. Skyrim/OpenPapyrus evaluates integer ordering as wrapping `(a - b) < 0` (`2147483647 - (-1) = -2147483648 < 0`), while `papyrus-wasm` emits standard `i32.lt_s`. This confirms the [alignment audit](../development/alignment-audit.md) in-game.

## Performance and memory measurements (Run 2)

| Metric | Rust | C++ |
| --- | --- | --- |
| Cold compile time (`B25` log) | `0.60 ms – 1.17 ms` (`Wrap` 0.60 ms, `BatchProperty` 0.63 ms, `Arithmetic` 0.66 ms, `Branch` 0.93 ms, `OtherArrays` 1.17 ms) | `0.58 ms – 1.02 ms` (`Wrap` 0.58 ms, `Branch` 0.69 ms, `Arithmetic` 0.83 ms, `WaitLoop` 1.02 ms) |
| Warm `Branch(32)` median (`n = 12`, G09) | `exec = 3.6 µs`, `store = 22.3 µs`, `total = 29.5 µs` (`p95 = 30.7 µs`) | `exec = 3.6 µs`, `store = 22.7 µs`, `total = 30.4 µs` (`p95 = 31.1 µs`) |
| `RustPortProbe.Run` warm (`n = 2`, G09) | `exec = 2.0–2.8 µs`, `store = 20.3–22.2 µs`, `total = 26.4–26.8 µs` | — |
| `BatchProperty(42)` (`n = 1`, G09) | `exec = 13.9 µs`, `store = 38.0 µs`, `total = 55.5 µs` | — |
| Process memory delta across full run | Working set `2480.12 MB → 2487.79 MB` (`+7.67 MB`); private `3497.09 MB → 3502.66 MB` (`+5.57 MB`) | Shared process |

## Prioritized bugs and recommended fixes

1. **P1 · `ARRAY_FINDELEMENT` / `ARRAY_RFINDELEMENT` host callback returns `-1` for all array types (`E01`, `E02`, `E04` on both C++ and Rust).** `Length`, `Get`, and `Set` all succeeded on the same arrays (`E01` returned `4 + (-1) + (-1) + 9 = 11`, `E02` returned `4 + (-1) = 3`), while `G08ArrayFindCallback` and `G08ArrayFindStrCallback` returned `-1`. Both functions uniquely guard on `arr->empty()` (whereas `Length`/`Get`/`Set` use `arr->size()`). Replace `arr->empty()` with `arr->size() == 0` and verify `Find`/`RFind` in-game.
2. **P1 · Rust compiler rejects any function with a `::nonevar` (`raw_type == 0`) local slot (`H01-RUST`, `G03-RUST` fallback).** Caprica allocates a `None`-typed `::nonevar` local whenever a script discards a call result (`Utility.Wait(0.25)`, `GoToState("Measured")`). `CompileRustProgram` rejects `raw_type == 0` in `fn.var_raw_types` before lowering. Allow `None` local slots (representing discarded/unused slots) in `papyrus-ir` and `skyrim-ffi` so `WaitLoop` and `BatchState` compile on Rust.
3. **P2 · Signed overflow integer comparisons (`C07-RUST`).** `papyrus-wasm` emits `i32.{lt,le,gt,ge}_s` instead of OpenPapyrus's wrapping subtraction `(a - b) cmp 0`. Decide whether to match Skyrim's wrapping overflow semantics in `papyrus-wasm` for exact VM parity.
4. **P3 · Test harness string casing assumption (`H01-VM`).** Skyrim's global `BSFixedString` table already interns `"X"` in uppercase, so `saved + "x"` yields `"held-XX"` even on the native Papyrus VM. Use a distinct string token or case-insensitive comparison in `validation_cases.py`.
5. **P3 · C++ translator `CALLSTATIC` lowering without `native_filter` (`G01-CPP`, `H01-CPP`).** No action needed because the project is retiring the C++ translator in favor of Rust.

## Verdict and next steps

**Broader Rust adoption is justified.** On every executed case except the two small gaps above (`::nonevar` slot acceptance and wrapping `CMP_*` overflow semantics), the Rust compiler matched or outperformed the C++ translator in both correctness and warm execution latency (`29.5 µs` vs `30.4 µs` median total) with zero crashes and clean save/load transitions.

Next authorized work (tracked in `.agents/tasks/pending/rust-only-runtime.md`):
- Remove the duplicate C++ translator from `src/runtime/pex_translator.cpp`.
- Expand `crates/wasm-runtime` and `crates/skyrim-ffi` to own Wasmtime execution and host callbacks, replacing `src/runtime/guest_call.cpp` and `wasmtime.dll`, so C++ remains strictly for SKSE, CommonLibSSE-NG, and OpenPapyrus VM hooks.
- Fix the P1 array `Find`/`RFind` and `::nonevar` issues as part of the Rust-only runtime migration and re-validate in Skyrim.
