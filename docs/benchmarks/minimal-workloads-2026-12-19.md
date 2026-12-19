# Minimal In-Game Workload Benchmark (2026-12-19)

Comparison of Skyrim-Wasm (`G08` + `G09` histograms) against the OpenPapyrus interpreter (`bEnabled=0` via `Skyrim-Wasm.ini`) on a minimal Skyrim AE `1.6.1170` setup.

## Environment

- Game: Skyrim SE/AE `1.6.1170` (`SKSE 2.2.6`)
- VM: Monorepo fork of OpenPapyrus `1.1.2` (`vendor/openpapyrus/`, statically linked `fmt` / `spdlog`)
- Plugin: `Skyrim-Wasm.dll` (Wasmtime, `G08` sync + `G08/Resumable`)
- Scripts: `PhaseEBaselineManual.esp`, `PhaseEBaselineQuest.pex`, `BenchWorkloads.pex` (50 calls per workload after a 1-call warmup, called directly from `PhaseEBaselineQuest.OnInit()` so each workload enters at `frames=2, tasklet=1, has_caller=1`)

## Results (50 Calls Each)

| Workload | Checksum (`last`) | OpenPapyrus (`bEnabled=0`) | Skyrim-Wasm (`bEnabled=1`) | `G09` Median (`exec` / `total`) | `G09` `p95` / `p99` (`total`) |
|---|---:|---:|---:|---:|---:|
| `MathLoop(10000)` | `124990000` | `0.320000 s` | `0.016001 s` | `10.5 µs` / `12.6 µs` | `21.7 µs` / `22.7 µs` |
| `ArrayFillSum(20)` | `118000` | `0.112000 s` | `0.032000 s` | `312.9 µs` / `323.5 µs` | `453.5 µs` / `485.6 µs` |
| `StringConcatLoop(200)` | `200` | `0.016000 s` | `0.016000 s` | `40.4 µs` / `79.0 µs` | `122.7 µs` / `127.7 µs` |
| `PropReadWriteLoop(1000)` | `1000` | `0.032000 s` | `0.016001 s` | `107.5 µs` / `115.3 µs` | `134.6 µs` / `160.7 µs` |
| `NativeCallLoop(100)` | `100` | `0.176001 s` | Did not finish in ~5 s (`G08/Resumable`) | — | — |

## Observations and Limitations

1. **Pure compute (`MathLoop(10000)`)**: `320 ms` in OpenPapyrus vs. `16 ms` wall-clock (`12.6 µs` median per-call total in `G09`, `0.63 ms` summed across 50 WASM calls; the remaining `~15 ms` is the Papyrus `While` caller loop + `Utility.GetCurrentRealTime()` frame quantization).
2. **Array and property loops (`ArrayFillSum(20)`, `PropReadWriteLoop(1000)`)**: `112 ms -> 32 ms` (~3.5x) and `32 ms -> 16 ms` (~2x) wall-clock, with `G09` medians of `323.5 µs` and `115.3 µs`.
3. **Strings (`StringConcatLoop(200)`)**: both measured `16 ms` wall-clock (at the `~16 ms` resolution floor of `Utility.GetCurrentRealTime()` in `OnInit`); `G09` measured `40.4 µs` exec / `79.0 µs` total per call.
4. **Native-heavy loop (`NativeCallLoop(100)`)**: `Utility.GetCurrentRealTime()` caused `NativeCallLoop` to compile as `G08/Resumable`, turning `50 x 100 = 5,000` calls into frame-paced SKSE task hops instead of running inline, so it did not finish within the ~5 s window whereas OpenPapyrus finished in `176 ms`.
5. **Discovered runtime gaps during setup**:
   - Calls dispatched from a `G08/Resumable` function start new stacks at `frames=1, has_caller_frame=0`, which `G08` currently skips (`OpenPapyrus` runs them instead).
   - A `G08/Resumable` member call on `Self` (`DispatchMethodCall1` on `rctx->self_obj`) stalled before entering `HookedScriptFunctionCall`.
