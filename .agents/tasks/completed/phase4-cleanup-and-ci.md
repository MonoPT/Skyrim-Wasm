# Phase 4: Compatibility tooling, docs/task reconciliation, and Linux cross-build CI fix

- Created & completed: 2026-12-30 on `rust-port`.
- Proposal: `docs/proposals/rust-parity-and-performance.md` (Section 5).

## Work

- [x] Diagnose failing GitHub Action (`ubuntu-24.04` `Cross-build Windows targets on Linux` failed on missing `x86_64-w64-mingw32-dlltool`)
- [x] Install `gcc-mingw-w64-x86-64` in `.github/workflows/standalone.yml` before `just cross`
- [x] Replace unguarded `SKSE::log::info` in `src/plugin/skse_entry.cpp` (`G08PropGetF32Callback`) with `WriteLog` so `windows-plugin` builds cleanly without CommonLib
- [x] Add multi-function PEX lookup (`parse_named_program` / `parse_named_resumable`) in `crates/papyrus-pex` and `--function <name>` in `examples/compile_scalar.rs`
- [x] Wire `tools/lab.py` (`prepare`, `compare`, `compare_trace`, `inspect-pex`) to compile and replay `Probe.pex` through the production Rust compiler alongside the Phase B reference compiler (closes Alignment Audit #4)
- [x] Add `test_prepare_and_compare_include_rust_compiler` in `tests/test_lab.py`
- [x] Reconcile `docs/development/alignment-audit.md`, `docs/proposals/rust-parity-and-performance.md`, and superseded task records (`SR01-bridge.md`, `phase-e.md`)
- [x] Verify with `just fmt`, `just check`, `just dist`, `skse-loader-test`, and live GitHub Actions workflow run
