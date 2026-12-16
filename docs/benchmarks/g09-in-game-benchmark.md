# G09 · In-game benchmark (WASM vs. OpenPapyrus AE 1.1.0)

16 December 2026 · [Phase E validation](../research/phase-e/README.md) · [Main proposal §13.2](../proposals/README.md#L560-L566)

**Summary:** On Steam Skyrim `1.6.1170.0` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`), Skyrim-Wasm reduced `Probe.Sum(1000)` (100 calls) from `48 ms` (3 frames) to `<= 16 ms` (1 frame) and `Probe.Sum(10000)` (50 calls) from `208 ms` (13 frames) to `<= 16 ms` (1 frame). Per-call isolated `wasmtime_store_t` creation and module instantiation takes `~1.0–1.4 µs`.

## Setup

- **Fixture:** `PhaseEBaselineQuest.psc` calling `Probe.Affine(16)` (53 bytes WASM) and `Probe.Sum(limit)` (89 bytes WASM) after a 2-call warmup (`Probe.Affine(16)`, `Probe.Sum(10)`).
- **Papyrus wall time:** `Utility.GetCurrentRealTime()` around each loop (quantized to ~16 ms game frames at 60 FPS).
- **C++ breakdown (`skyrimwasm.log`):** `std::chrono::steady_clock` around `PreparedGuest::invokeTimed` (`store_ns` = `wasmtime_store_new` + limiter + fuel + `wasmtime_instance_new` + export lookup; `exec_ns` = `wasmtime_func_call`; `total_ns` = full `HookedScriptFunctionCall` WASM path), aggregated every 50 calls.

## Papyrus wall-clock comparison

| Workload | Calls | OpenPapyrus AE 1.1.0 | Skyrim-Wasm (G07) | Result verified |
| --- | ---: | ---: | ---: | --- |
| `Probe.Affine(16)` | 500 | 16.0 ms (1 frame) | 16.0 ms (1 frame) | `41` |
| `Probe.Sum(0)` | 500 | 16.0 ms (1 frame) | 16.0 ms (1 frame) | `0` |
| `Probe.Sum(10)` | 500 | 16.0 ms (1 frame) | 16.0 ms (1 frame) | `45` |
| `Probe.Sum(100)` | 200 | 16.0 ms (1 frame) | 16.0 ms (1 frame) | `4950` |
| `Probe.Sum(1000)` | 100 | **48.0 ms** (3 frames) | **16.0 ms** (1 frame) | `499500` |
| `Probe.Sum(10000)` | 50 | **208.0 ms** (13 frames) | **16.0 ms** (1 frame) | `49995000` |

## C++ per-call WASM breakdown (50-sample buckets)

| Workload | Total calls | Store + Inst median | WASM Exec median | Total median | p95 | p99 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `Probe.Affine(16)` | 500 | 1.0–1.1 µs | 0.2 µs | 1.5–1.7 µs | 1.6–3.6 µs | 1.7–31.2 µs |
| `Probe.Sum(0)` | 500 | 1.0–1.1 µs | 0.2–0.3 µs | 1.5–1.6 µs | 1.6–2.7 µs | 1.7–3.0 µs |
| `Probe.Sum(10)` | 500 | 1.0–1.2 µs | 0.2–0.3 µs | 1.5–1.8 µs | 1.6–2.8 µs | 1.7–19.8 µs |
| `Probe.Sum(100)` | 200 | 1.0–1.1 µs | 0.3 µs | 1.6–1.7 µs | 1.8–2.6 µs | 2.3–3.2 µs |
| `Probe.Sum(1000)` | 100 | 1.1–1.2 µs | 0.7–0.8 µs | 2.0–2.3 µs | 3.0–4.2 µs | 4.0–4.8 µs |
| `Probe.Sum(10000)` | 50 | 1.4 µs | 5.6 µs | 7.4 µs | 9.1 µs | 10.5 µs |

## Conclusions

1. **Store pooling is not an immediate bottleneck:** Per-call `wasmtime_store_t` creation + instantiation is `~1.0–1.4 µs`, which is negligible compared to a 16 ms Skyrim frame. Keeping isolated per-call stores is safe and fast for synchronous scalar functions.
2. **Loop-heavy functions benefit strongly:** At `N = 1000` and `N = 10000`, WASM execution eliminates multi-frame Papyrus interpreter stalls (`208 ms` -> `<= 16 ms`, `7.4 µs` per call in WASM vs. `~4.16 ms` per call in OpenPapyrus including caller loop).
3. **Trivial 1-op functions are already sub-frame in both:** Compiling short non-looping functions (`Affine`) saves negligible frame time on its own; `S9-G08` should prioritize compute loops.
