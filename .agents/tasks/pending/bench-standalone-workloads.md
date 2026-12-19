# Standalone workload benchmark (WASM vs. reference interpreter)

- Started / last updated: 2026-12-18 (pending)
- Requested outcome and acceptance criteria:
  - Measure translated WASM execution time (via Wasmtime) vs. the reference Papyrus interpreter on tight math, array, string, and mocked native-call loops without requiring Skyrim.
  - Separate store/instance setup cost from inner loop execution time.
  - Record median, p95, p99, sample counts, and CPU/toolchain details under `docs/benchmarks/`.
- Established behavior to preserve:
  - Keep standalone tools and tests (`just check`) usable without Skyrim.
- Explicit exclusions and dependencies:
  - Deferred while running the minimal in-game benchmark first (`bench-minimal-skyrim-workloads.md`).
- Relevant files and evidence:
  - `src/runtime/pex_translator.cpp`
  - `src/runtime/guest_call.cpp`
  - `tests/translator.cpp`

## Work

- [ ] Move to `ongoing/` when started
- [ ] Add standalone benchmark harness for math, array, string, and host-callback loops
- [ ] Run warmed multi-sample measurements and record results in `docs/benchmarks/`
- [ ] Verify with `just fmt` and `just check`

## Decisions and handoff

- User requested creating this as a pending task on 2026-12-18 while starting the minimal in-game benchmark first.

## Completion

- Pending
