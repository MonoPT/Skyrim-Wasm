**Current status (2026-12-15)** — The user accepts OpenPapyrus AE 1.1.0 as working. G01 is accepted by assumption. G02 awaits authorization for D10 observation. No mod-only retest is required.

## History

2026-12-14 phase-e. Apply the OpenPapyrus license, run standalone Phase E checks where possible and summarize research. Preserve production behavior. Next verify sources and test results.
Upstream clang-cl 19 rejected -fwrapv. Windows WASM stress and callback checks passed under Wine. Verify process restart and failure paths next.
2026-12-14. Both clean Windows tests under Wine passed with fresh PEX, 14,000 output checks, 1,000 queue completions, trap recovery, cross-process restore and schema rejection per run. See docs/research/phase-e/README.md. No game validation yet.
2026-12-14 D08 verified unmodified OpenPapyrus AE `1.0.2.0` startup on Steam Skyrim `1.6.1170.0` / SKSE `2.2.6`: the effective DLL matched D06, and fresh logs report replacement VM initialization and Papyrus registration. The user confirmed a normal exit in the disposable session without Skyrim-Wasm. The user confirmed the matching Address Library data file was present in the deployed profile and the disposable save, reload, and return-to-menu checks passed. [I0](../completed/i0-runtime.md) and [D09](../completed/D09-baseline-calls.md) are complete. G02–G12 remain open. The earlier upstream build issue is historical.

2026-12-15. G01 passed on 1.0.2.0. G02 awaits authorized D10 observation and D11 selection locally. Keep 1.0.3 evidence separate.

2026-12-15. The 1.1.0 source review leaves G02 unchanged. No newer binary has passed I0 in this review.
