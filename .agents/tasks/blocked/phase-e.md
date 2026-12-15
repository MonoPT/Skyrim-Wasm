**Current status (2026-12-15)** — **G01, G02, G03, and G07 (Probe)** passed in Skyrim 1.6.1170 / SKSE 2.2.6 / OpenPapyrus AE 1.1.0. **G04–G06** and **G08–G12** remain open.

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
