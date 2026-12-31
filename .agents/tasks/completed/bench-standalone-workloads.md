# Phase 3: Standalone workload benchmark and Wasmtime InstancePre + pooling optimization

- Started: 2026-12-30 on `rust-port` (moved from `pending/bench-standalone-workloads.md`).
- Completed: 2026-12-30 on `rust-port`.
- Proposal: `docs/proposals/rust-parity-and-performance.md` (Section 4).
- Benchmark report: `docs/benchmarks/standalone-wasm-runtime-2026-12-30.md`.

## Work

- [x] Move from `pending/` to `ongoing/`
- [x] Add standalone workload benchmark harness (`crates/wasm-runtime/examples/bench_workloads.rs`)
- [x] Run warmed 2,000-sample release baseline measurements separating `store_ns`, `exec_ns`, and `total_ns`
- [x] Implement shared `Linker<HostState>`, per-module `wasmtime::InstancePre<HostState>`, O(1) `u64` callback-presence bitmask, stack `[Val; 16]` args, and single `set_fuel` in `crates/wasm-runtime/src/host.rs` and `callbacks.rs`
- [x] Evaluate and enable `PoolingAllocationConfig` (`64` slots, `4 MiB` max memory, `64 KiB` resident page, `memory_init_cow(false)`, with on-demand fallback) backed by measured wins
- [x] Add concurrent memory-isolation test (`pooled_instance_pre_isolates_memory_and_supports_concurrent_calls`)
- [x] Record full before/after report in `docs/benchmarks/standalone-wasm-runtime-2026-12-30.md`
- [x] Verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, and `rust-validation-plugin`

## Verification

- `cargo run --release -p wasm-runtime --example bench_workloads` (200 warmup, 2,000 samples):
  - `single_member_read`: `3.20 µs` → `1.20 µs` (`2.67x`; store `2.70 µs` → `0.90 µs`)
  - `array_sum_loop_200`: `5.00 µs` → `2.30 µs` (`2.17x`; store `3.40 µs` → `0.90 µs`)
  - `member_rw_loop_100`: `4.70 µs` → `2.20 µs` (`2.14x`; store `3.30 µs` → `0.90 µs`)
  - `string_concat_loop_50`: `32.40 µs` → `17.40 µs` (`1.86x`)
  - `resumable_2step_cycle`: `84.50 µs` → `53.60 µs` (`1.58x`)
- `just fmt`: clean
- `just check`: passed (all formatters/linters, 25 Rust tests, all 6 C++ Xmake tests, 2,326 native comparisons, 51 Python tests)
- `just dist`, `xmake build skse-loader-test rust-validation-plugin`, and `skse-loader-test.exe dist\SKSE\Plugins\Skyrim-Wasm.dll`: passed
- Not yet tested in-game with Skyrim SE / OpenPapyrus 1.1.4.0
