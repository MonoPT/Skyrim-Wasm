# Batch 2.5 · Windows and Skyrim Rust validation

- Started and updated 2026-12-30 on rust-port.
- Verify Windows x64 builds, prepare an isolated single-trigger MO2 session, then collect per-backend evidence and restore settings after a confirmed launch.
- Preserve the original probe, checker, production defaults, profiles and saves. Exclude Debug.pex, Batch 3, Mudcrab and in-game SW01.
- See [probe guide](../../../docs/development/rust-probe.md) and [coverage](../../../docs/compatibility/opcodes.md).

## Work

- [x] Review baseline and scope. Local and remote match 6d2e020, directly after 9aa5d96.
- [ ] Inventory environment, run recipes and verify linkage and kit hashes.
- [ ] Build and test isolated selectors, fixtures, evidence collection and rollback.
- [ ] Verify readiness and request launch confirmation.
- [ ] Capture live results, run original verifier, report limitations and restore profile.

## Decisions and handoff

The original checker expects exactly one INI allow entry. Keep additional test selection separate. Use the existing C++ host in Skyrim. Doctor and setup passed. Steam 1.6.1170, SKSE 2.2.6, game Data OpenPapyrus 1.1.0 and Caprica hashes match D09 and G11. MO2 Default has a Skyrim WASM mod with a different OpenPapyrus binary and PhaseEBaselineManual. Keep it separate. Crash Logger 1.25, SKSE and Papyrus log paths located. VS 2022 Community, Rust and Cargo 1.100 MSVC, Xmake 3.1.3, just 1.59, PowerShell 7.7 and uv Python 3.12.16 available. Windows checks started.

## Completion

No live evidence yet.

## Blocked decision · 2026-12-30

The historical game Data DLL (afa89c52…) does not satisfy the exact hash gate in src/plugin/openpapyrus_abi.h and src/plugin/skse_entry.cpp. The existing MO2 mod contains the required 1b95a13f… DLL. Asked whether to verify its provenance and version and isolate it in the disposable profile or retain the historical DLL pending a compatibility review. No deployment or launch. Windows check started before the pause, result pending review. Resume with the user's decision.

2026-12-30. User declined reuse of the MO2 DLL and requested newer OpenPapyrus from GitHub. The current hash pins the custom 1.1.2 fork with latent exports. Upstream version and interface comparison pending.

Baseline just check exited 101. reload_retires_old_completions_and_preserves_fuel returned InvalidModule at crates/wasm-runtime/tests/lifecycle.rs line 71. Three other lifecycle tests passed. Asked whether to investigate and fix this first, then upgrade, or defer it and proceed with the upgrade only. No plugin edits, deployment or launch.
2026-12-30. User approved investigating and fixing the Windows failure first, then upgrading OpenPapyrus from GitHub. Reproduce the baseline failure next.
Reproduced lifecycle.rs:71 in isolation. Diagnostic run showed 10000 -> 5903 and 5847 -> 1750 on instantiation, then an out-of-fuel trap on the second reload. Separated bounded initialization from guest execution. All five lifecycle tests pass, including the original failure, one-unit exhaustion and exact budget preservation. Reviewed README, justfile, diff and setup guidance. Full Windows check running.
Windows just check passed after the fuel fix, including 6 native targets, 2326 native comparisons and 50 Python tests. No game run. Next compare OpenPapyrus tag 1.1.4 (e191d51e2ed6d2160a7fa8cb6ce4c4cc09e1e953) with the 1.1.2 fork.
