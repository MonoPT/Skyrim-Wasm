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

2026-12-30. Pushed the verified fuel fix as 7d686af. Applied upstream 1.1.4 engine and build changes locally. Compared with tag e191d51e2ed6d2160a7fa8cb6ce4c4cc09e1e953. Only 26 lines for our latent integration differ in src. Updated guides locally. Saved preflight logs and MO2 config under ignored build. Verified five function addresses and three slots against the old PDB and DLL. No deployment.

Blocked on the new upstream dependency. The isolated clang-cl build failed at CodeTasklet.cpp:1543 because CommonLib f2483110e5a5394e3f06d794e882765ee0834d28 lacks ObjectTypeInfo::LookupMemberVariableName. Asked whether to fetch and pin a compatible isolated revision or leave the upgrade blocked. Next build the fork, verify exports, addresses, hash and loader, then continue Batch 2.5.
2026-12-30. User authorized updating needed dependencies in the project directory without backward compatibility. Preserve local edits and installed profiles. Next pin virtualmachine-re for 1.1.4.
Switched the in-project OpenPapyrus CommonLib checkout to 42b03c38a139de71b7a38f562cc416422e62ebe7 (virtualmachine-re at 1.1.4 release), OpenVR 60eb187801956ad277f1cae6680e3a410ee0873b. Saved the prior local include removal as a patch and stash. Upstream now includes that removal and the required method. Rebuilding in build/sr25-op114.
OpenPapyrus 1.1.4.0 x64 built with both latent exports, static fmt/spdlog and SHA-256 5a3e87b819a90a8c75c8a7222384904e63e5b0f5d4b655573d6d037b4451eebf. Reproduced old addresses then verified all five new PDB functions and three unique .rdata slots. Retained the 0x9318 lock offset verified by upstream static_assert. Updated pin, log and guides. Older DLLs are intentionally rejected. Windows just check and just prepare-rust-probe passed. Verified 6/6 manifest hashes, no Debug.pex, MSVC x64 exports, Rust library symbols, delay-loaded Wasmtime and both mock loader runs including missing and mismatched DLL rejection. Restored prior log. New shared fixture drafts pending compilation. Next build the isolated harness and verify evidence before launch.
