# Phase E & M0–M3 Queue Tracker

**Current status (2026-12-15)** — Unblocked and active in `pending/`. **G01, G02, G03, and G07 (Probe)** passed in Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0. **G04–G06** and **G08–G12** remain open and are tracked in the prioritized pending tasks below.

## Prioritized Queue & Parallelism

| Priority | Task | Closes | Can run simultaneously with | Serializes with |
| --- | --- | --- | --- | --- |
| **P1** | [G09-in-game-benchmark.md](G09-in-game-benchmark.md) | I5 / S5 timing, G09 | `S3-G04-G05` Phase 1 (PDB/source audit), `S9-G08` compiler/tests, `doc-status-cleanup`; can batch `S4-G06` callback-order logging probe | `src/plugin/skse_entry.cpp` & MO2 runs |
| **P2** | [S3-G04-G05-native-latent-roundtrip.md](S3-G04-G05-native-latent-roundtrip.md) | M0, S3, I2, G04, G05 | Phase 1: P1, P4, `doc-status-cleanup`; Phase 2: P4 compiler/tests, `doc-status-cleanup` | Phase 2 plugin hooks & MO2 runs; unblocks P3 & P5 |
| **P3** | [S4-G06-durable-save-reload.md](S4-G06-durable-save-reload.md) | I4, S4, G06 | Callback-order probe batched in P1/P2; full impl runs with P4 compiler/tests & P5 Rust scaffolding | Blocked on P2 for continuation; plugin/MO2 runs |
| **P4** | [S9-G08-general-pex-selection.md](S9-G08-general-pex-selection.md) | S9, G08 | Compiler, config & unit tests run alongside P1, P2, P3, P5, `doc-status-cleanup` | Final `skse_entry.cpp` hook & MO2 G08 run |
| **P5** | [S8-author-sdk-rust-guest.md](S8-author-sdk-rust-guest.md) | S8 (Pillar 1) | Guest crate & standalone C API test run alongside P3 & P4 | End-to-end Skyrim run waits for P2 & P3 |
| **Cleanup** | [doc-status-cleanup.md](doc-status-cleanup.md) | Docs sync | Anything (zero code/MO2 overlap) | — |

### What can run simultaneously

- **Parallel Track A (Plugin / Skyrim game sessions — serialize `src/plugin/skse_entry.cpp` & MO2 launches):** `P1 (G09)` → `P2 (S3 / G04–G05)` → `P3 (S4 / G06)`. Note: `P3`'s read-only SKSE save/load callback-order logging probe can be batched into `P1` or `P2`'s game run.
- **Parallel Track B (Read-only upstream PDB/source analysis — zero code conflicts):** `P2`'s OpenPapyrus AE 1.1.0 suspension/latent seam audit can run simultaneously with `P1 (G09)` and `P4 (G08)`.
- **Parallel Track C (Standalone compiler & offline tests — zero conflict with `skse_entry.cpp`):** `P4`'s `src/runtime/pex_translator.*`, config parsing, and `tests/translator.cpp` expansion can run simultaneously with `P1`, `P2`, and `P3`; only final plugin wiring and `G08` in-game verification need to serialize with Track A.
- **Parallel Track D (Guest toolchain scaffolding & doc cleanup — zero conflicts):** `doc-status-cleanup.md` can run simultaneously with anything; `P5`'s Rust `wasm32-unknown-unknown` guest build scaffolding and standalone C API smoke test can run simultaneously with `P3` and `P4`.

## Deferred gates (do not start yet)

- **G10 (multi-plugin API):** Deferred until S3 (`P2`) and S4 (`P3`) prove the required VM seams and ownership contracts ([proposal §11 S7](../../../docs/proposals/README.md#L487-L505)).
- **G11 (other runtimes — SE 1.5.97 / 1.7.104):** Deferred until core async, save/reload, and general selection settle on Steam Skyrim 1.6.1170 / AE 1.1.0 ([proposal §2.2](../../../docs/proposals/README.md#L38-L45)).
- **G12 (sustained stress):** Deferred until async, caching, and save/reload (`P2`, `P3`, `P4`) are in place ([proposal §13.1](../../../docs/proposals/README.md#L540-L558)).
- **S6 (compiled latent PEX):** Deferred until S3 (`P2`), S4 (`P3`), and S5/S9 (`P1`, `P4`) are working.

## History

2026-12-14 phase-e. Apply the OpenPapyrus license, run standalone Phase E checks where possible and summarize research. Preserve production behavior. Next verify sources and test results.
Upstream clang-cl 19 rejected -fwrapv. Windows WASM stress and callback checks passed under Wine. Verify process restart and failure paths next.
2026-12-14. Both clean Windows tests under Wine passed with fresh PEX, 14,000 output checks, 1,000 queue completions, trap recovery, cross-process restore and schema rejection per run. See docs/research/phase-e/README.md. No game validation yet.
2026-12-14 D08 verified unmodified OpenPapyrus AE `1.0.2.0` startup on Steam Skyrim `1.6.1170.0` / SKSE `2.2.6`: the effective DLL matched D06, and fresh logs report replacement VM initialization and Papyrus registration. The user confirmed a normal exit in the disposable session without Skyrim-Wasm. The user confirmed the matching Address Library data file was present in the deployed profile and the disposable save, reload, and return-to-menu checks passed. [I0](../completed/i0-runtime.md) and [D09](../completed/D09-baseline-calls.md) are complete. G02–G12 remain open. The earlier upstream build issue is historical.

2026-12-15. G01 passed on 1.0.2.0. G02 awaits authorized D10 observation and D11 selection locally. Keep 1.0.3 evidence separate.

2026-12-15. The 1.1.0 source review leaves G02 unchanged. No newer binary has passed I0 in this review.
2026-12-15. Completed D10, D11, D12, G07 (Probe), F08, F09, and R22 on OpenPapyrus AE 1.1.0 (`afa89c52b2208d0269d64aedc708123ad043eb7e55555ecb03ddb40a2176dc62`):
- G01: Accepted by user for AE 1.1.0.
- G02: `Baseline()`, `Control()`, `Nested(16)` returned `8, 8, 42` in D10; `PhaseECaller.Original` returned `41` (`Baseline() = 42`) and `40` (`Baseline() = 41`) from Wasmtime in D11/D12.
- G03: Wasmtime 48.0.11 (`wasmtime.dll`) loaded in Skyrim at `PostLoad` and ran `skyrim-wasm-guest.wasm`.
- G07 (Probe): In-process `PackedInstructionStream`-to-WASM translator ran `Probe.Affine` (53 bytes) and `Probe.Sum` (89 bytes) across all 2,326 R22 cases (`324` `Sum`, `2,002` `Affine`) matching the Phase B interpreter and standalone Wasmtime C API; ineligible `Probe.Divide` and `Probe.Indirect` fell back to OpenPapyrus.
- Open: G04 (native/latent calls), G05 (cancellation), G06 (save/reload), G08 (general non-`Probe` scripts/overrides), G09 (frame-time benchmarks), G10 (multi-plugin API), G11 (other runtimes), G12 (sustained stress).
