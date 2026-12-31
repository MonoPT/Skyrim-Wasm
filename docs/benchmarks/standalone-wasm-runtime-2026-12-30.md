# Standalone wasm-runtime workload benchmark (`InstancePre` + pooling allocator)

- **Date:** 2026-12-30
- **Branch:** `rust-port`
- **Hardware:** AMD Ryzen 5 8400F 6-Core Processor (12 logical CPUs), Windows x64
- **Toolchain:** `rustc 1.100.0 (0ef1bc386 2026-11-09)`, Wasmtime `48.0.11`, Cargo `--release` profile
- **Harness:** [`crates/wasm-runtime/examples/bench_workloads.rs`](../../crates/wasm-runtime/examples/bench_workloads.rs) (`cargo run --release -p wasm-runtime --example bench_workloads`)
- **Methodology:** Each workload verifies exact functional output before timing, runs `200` warmup iterations (discarded), and records `2,000` steady-state samples separating store/instantiation setup (`store_ns`) from inner Wasm execution (`exec_ns`) and full end-to-end call duration (`total_ns`, which also includes `Store` drop / memory cleanup).

## Configurations compared

1. **Baseline (`4dc427d`)**: Per-call `Linker::new` + `define_host_callbacks` closure registration + `linker.instantiate`, Wasmtime default on-demand allocator (`VirtualAlloc`/`VirtualFree` per linear-memory call).
2. **`InstancePre` only**: Process-wide shared `Linker<HostState>`, pre-linked `wasmtime::InstancePre<HostState>` per compiled `PreparedHost`, O(1) `u64` callback-presence bitmask check, stack `[Val; 16]` argument buffer, single `set_fuel`.
3. **`InstancePre` + `PoolingAllocationConfig` (final)**: Same as (2), plus bounded Wasmtime pooling allocator (`64` concurrent slots, `4 MiB` max memory reservation, `64 KiB` guard page, `linear_memory_keep_resident(64 KiB)`, `memory_init_cow(false)`), with automatic fallback to on-demand allocation if pool reservation fails.

## Steady-state results (2,000 samples, release)

### Median (`p50`) total call latency and setup breakdown

| Workload | Baseline total p50 (store / exec) | `InstancePre` only total p50 (store / exec) | `InstancePre` + Pooling (64 slots) total p50 (store / exec) | Total speedup vs. baseline |
| --- | ---: | ---: | ---: | ---: |
| `single_add_no_imports` | `1.30 µs` (`0.90` / `0.10`) | `1.40 µs` (`0.90` / `0.10`) | `1.40 µs` (`0.90` / `0.10`) | `0.93x` (noise floor; no imports/memory) |
| `single_member_read` | `3.20 µs` (`2.70` / `0.10`) | `1.20 µs` (`0.90` / `0.10`) | `1.20 µs` (`0.90` / `0.10`) | **`2.67x`** (`store` **`3.00x`**) |
| `math_sum_loop_1000` | `2.70 µs` (`0.80` / `1.60`) | `2.60 µs` (`0.80` / `1.60`) | `2.60 µs` (`0.80` / `1.60`) | `1.04x` (no imports/memory) |
| `array_sum_loop_200` | `5.00 µs` (`3.40` / `1.20`) | `2.30 µs` (`0.90` / `1.20`) | `2.30 µs` (`0.90` / `1.20`) | **`2.17x`** (`store` **`3.78x`**) |
| `string_concat_loop_50` | `32.40 µs` (`6.80` / `7.30`) | `34.50 µs` (`5.30` / `6.80`) | `17.40 µs` (`4.90` / `6.80`) | **`1.86x`** (`-15.0 µs`) |
| `member_rw_loop_100` | `4.70 µs` (`3.30` / `1.10`) | `2.20 µs` (`0.90` / `1.10`) | `2.20 µs` (`0.90` / `1.10`) | **`2.14x`** (`store` **`3.67x`**) |
| `resumable_2step_cycle` | `84.50 µs` (mean `89.24`) | `85.60 µs` (mean `90.94`) | `53.60 µs` (mean `56.88`) | **`1.58x`** (`-30.9 µs`) |

### Tail latency and spread (`InstancePre` + Pooling, 64 slots)

| Workload | `store p50` | `store p95` | `store p99` | `exec p50` | `exec p95` | `total p50` | `total mean` | `total min / max` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `single_add_no_imports` | `0.90 µs` | `1.00 µs` | `1.10 µs` | `0.10 µs` | `0.20 µs` | `1.40 µs` | `1.45 µs` | `1.00 / 8.20 µs` |
| `single_member_read` | `0.90 µs` | `1.00 µs` | `1.60 µs` | `0.10 µs` | `0.20 µs` | `1.20 µs` | `1.32 µs` | `1.10 / 74.30 µs` |
| `math_sum_loop_1000` | `0.80 µs` | `0.90 µs` | `0.90 µs` | `1.60 µs` | `1.70 µs` | `2.60 µs` | `2.68 µs` | `2.50 / 9.50 µs` |
| `array_sum_loop_200` | `0.90 µs` | `1.00 µs` | `1.00 µs` | `1.20 µs` | `1.30 µs` | `2.30 µs` | `2.39 µs` | `2.20 / 9.20 µs` |
| `string_concat_loop_50` | `4.90 µs` | `8.40 µs` | `11.10 µs` | `6.80 µs` | `7.20 µs` | `17.40 µs` | `18.22 µs` | `16.40 / 89.80 µs` |
| `member_rw_loop_100` | `0.90 µs` | `1.30 µs` | `1.90 µs` | `1.10 µs` | `1.40 µs` | `2.20 µs` | `2.28 µs` | `2.10 / 27.30 µs` |
| `resumable_2step_cycle` | `53.50 µs` | `73.10 µs` | `87.70 µs` | `—` | `—` | `53.60 µs` | `56.88 µs` | `48.30 / 138.50 µs` |

## Findings and limits

1. **`InstancePre<HostState>` eliminates host-callback linking overhead:** Store setup for host-importing scalar functions (`single_member_read`, `array_sum_loop_200`, `member_rw_loop_100`) dropped from `2.70–3.40 µs` down to `0.90 µs` — identical to zero-import modules (`single_add_no_imports`).
2. **Linear-memory `Store::drop` dominated string and resumable calls:** In the baseline, `string_concat_loop_50` spent `6.80 µs` in setup + `7.30 µs` in Wasm execution, yet `32.40 µs` total (`~18.3 µs` in `VirtualFree` teardown). Pooling with `linear_memory_keep_resident(64 KiB)` and `memory_init_cow(false)` cut `string_concat_loop_50` from `32.40 µs` to `17.40 µs` (`1.86x`) and `resumable_2step_cycle` from `84.50 µs` to `53.60 µs` (`1.58x`), while reserving ~260 MiB virtual address space and keeping at most 4 MiB resident across 64 concurrent slots.
3. **Limitations:** These are standalone offline measurements with mocked C callbacks, not in-game Skyrim SE / OpenPapyrus traces. Real in-game speedups still require an AE 1.6.1170 + OpenPapyrus 1.1.4.0 run.
