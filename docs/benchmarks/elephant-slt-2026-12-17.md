# G08 · Elephant's Script Latency Tester A/B comparison

17 December 2026 · [G09 compute benchmark](g09-in-game-benchmark.md) · [Opcode matrix](../compatibility/opcodes.md)

**Summary:** On a real modded Skyrim AE `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` save with **20 real game/mod functions** translated and executed in WASM (`zero` runtime errors/traps), *Elephant's Script Latency Tester* measured **~48 ms** with `bEnabled=1` vs. **48 ms** with `bEnabled=0` (baseline OpenPapyrus).

## Setup

- **Runtime:** Steam Skyrim `1.6.1170.0`, SKSE `2.2.6`, OpenPapyrus AE `1.1.0`, `Skyrim-Wasm.dll` (`G08` hybrid `CommonLibSSE-NG` + synchronous `NativeFunctionBase::MarshallAndDispatch` fallback + strings + arrays `30..33`).
- **A/B method:** Two launches on the same save (`bEnabled=1` vs. `bEnabled=0` in `Skyrim-Wasm.ini`), running *Elephant's Script Latency Tester*.

## Results

| Mode | Translated functions | Runtime errors/traps | Elephant SLT average |
| --- | ---: | ---: | ---: |
| Skyrim-Wasm (`bEnabled=1`, pre-optimization) | 20 | 0 | ~48 ms |
| Skyrim-Wasm (`bEnabled=1`, filtered imports + direct tasklet dispatch) | 20 | 0 | 47–48 ms |
| OpenPapyrus baseline (`bEnabled=0`) | 0 | — | 48 ms |

### `G09` Breakdown (`skyrimwasm.log`)

`Quest.GetStageDone` (`n=50` bucket):

| Metric | Before | After | Change |
| --- | ---: | ---: | ---: |
| `med_store_ns` | `104,300 ns` (~104.3 µs) | `7,900 ns` (~7.9 µs) | ~13.2x faster |
| `med_exec_ns` | `16,544,100 ns` (~16.54 ms) | `700 ns` (~0.7 µs) | ~23,600x faster |
| `med_total_ns` | `16,656,300 ns` (~16.66 ms) | `9,500 ns` (~9.5 µs) | ~1,753x faster |
| `p95_total_ns` | `17,158,400 ns` (~17.16 ms) | `13,500 ns` (~13.5 µs) | ~1,271x faster |
| `p99_total_ns` | `17,204,400 ns` (~17.20 ms) | `49,600 ns` (~49.6 µs) | ~347x faster |

## Observations

1. **Zero regression:** Offloading 20 real game/mod functions to WASM ran cleanly with no latency penalty and no traps.
2. **Eliminating main-thread round-trip & unused host imports:** Filtering `defineHostCallbacks` to `imported_env_names` (and bypassing `wasmtime_linker_new` when empty) cut `Quest.GetStageDone` store setup from `104.3 µs` to `7.9 µs`. Switching thread-safe getters (`RunDirectTask`) and `CanBeCalledFromTasklets()` natives off `RunMainThreadTask` (`AddTask`) eliminated the 1-frame (~16.5 ms) wait, dropping `med_exec_ns` from `16.54 ms` to `700 ns` (`med_total_ns` `9.5 µs`).
3. **Workload mix:** Most of the 20 translated functions are startup, menu, or event-registration handlers (`OnGameReload`, `RegisterEvents`, `UpdateWidget*`) rather than sustained compute loops, and Elephant SLT's own polling loop (`Utility.Wait`) remains Papyrus frame-bound (~47–48 ms).
