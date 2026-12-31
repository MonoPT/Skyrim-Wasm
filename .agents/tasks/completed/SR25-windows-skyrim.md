# Batch 2.5 · Windows and Skyrim Rust validation

- Started and updated 2026-12-30 on rust-port.
- Verify Windows x64 builds, prepare an isolated single-trigger MO2 session, then collect per-backend evidence and restore settings after a confirmed launch.
- Preserve the original probe, checker, production defaults, profiles and saves. Exclude Debug.pex, Batch 3, Mudcrab and in-game SW01.
- See [probe guide](../../../docs/development/rust-probe.md) and [coverage](../../../docs/compatibility/opcodes.md).

## Work

- [x] Review baseline and scope. Local and remote match 6d2e020, directly after 9aa5d96.
- [x] Inventory environment, run recipes and verify linkage and kit hashes.
- [x] Build and test isolated selectors, fixtures, evidence collection and rollback.
- [x] Verify readiness and request launch confirmation.
- [x] Capture live results, run original verifier, report limitations and restore profile.

## Decisions and handoff

The original checker expects exactly one INI allow entry. Keep additional test selection separate. Use the existing C++ host in Skyrim. Doctor and setup passed. Steam 1.6.1170, SKSE 2.2.6, game Data OpenPapyrus 1.1.0 and Caprica hashes match D09 and G11. MO2 Default has a Skyrim WASM mod with a different OpenPapyrus binary and PhaseEBaselineManual. Keep it separate. Crash Logger 1.25, SKSE and Papyrus log paths located. VS 2022 Community, Rust and Cargo 1.100 MSVC, Xmake 3.1.3, just 1.59, PowerShell 7.7 and uv Python 3.12.16 available. Windows checks started.

## Completion

Completed 2026-12-30 on `rust-port`. See [docs/compatibility/rust-port-validation-2026-12-30.md](../../../docs/compatibility/rust-port-validation-2026-12-30.md).

- Run 1 (`capture-run1`, 0 crashes) verified `A01-A05`, `F02-RUST`, and `I01`/`I02` save/load, and uncovered 3 bugs (case-sensitive static script matching, missing scalar member variables in Rust bridge/compiler, and `OnInit` self-reentrant resumable deadlock + missing `rk == 2` `CALLPARENT`).
- Fixed all 3 bugs, added `CheckScalarMembers` tests in `tests/rust_bridge.cpp`, passed full Windows `just check`, rebuilt `rust-validation-plugin` (`803fe2a6…`), and captured Run 2 (`capture-run2`, 0 crashes).
- Run 2 passed `python tools/check_rust_probe.py` (`Rust and caller logs agree on all three returns.`) and produced 86 `PASS`, 8 `FAIL`, 2 `INCONCLUSIVE`, 4 `FALLBACK`, 4 `UNSUPPORTED`, 2 `NOT TESTED` (with `I01`/`I02` save/load verified clean in `skyrimwasm.log`, epochs `3->4` and `6->7`).
- Remaining prioritized findings documented (`ARRAY_FINDELEMENT`/`RFINDELEMENT` host `arr->empty()`, `::nonevar` raw type 0 local slot rejection in Rust, `C07-RUST` signed overflow comparison, `H01-VM` case-folded `"X"` literal).
- Restored `C:\Modding\MO2\mods\Skyrim WASM` from backup. Follow-up Rust-only compiler and Wasmtime runtime migration tracked in `.agents/tasks/pending/rust-only-runtime.md`.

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

2026-12-30. Handoff resumed after Codex hit usage quota. User confirmed finishing Batch 2.5 Skyrim validation first, then removing the C++ translator and porting the Wasmtime runtime to Rust so C++ only handles SKSE, CommonLib and OpenPapyrus glue (tracked in pending/rust-only-runtime.md). Validation kit built at build/validation/49f045dc-972b-42b4-ac9c-e09b1d7a9476/Data (13 files, 8 PEX verified, no Debug.pex). Formatted tools/validation_report.py and passed full Windows just check (all Rust, C++ and Python suites). Per user instruction, removed the extra SR25-Rust-Validation MO2 profile/mod, backed up SKYRIM_WASM_MO2_MOD (C:\Modding\MO2\mods\Skyrim WASM) to build/sr25-session-20261230/backup/Skyrim WASM, and deployed the 13 validation kit files plus OpenPapyrus 1.1.4.0 (DLL + PDB) into C:\Modding\MO2\mods\Skyrim WASM with verified SHA-256 hashes and no Debug.pex.

2026-12-30 (run1 captured at build/sr25-session-20261230/capture-run1). Zero crashes. Verified A01-A05 PASS (OpenPapyrus 1.1.4.0 + Skyrim-Wasm + Wasmtime + hooks), F02-RUST (BatchMembers) PASS on Rust (1.05ms compile, RESUME -> 42), and I01/I02 save+load both clean (world epochs 3->4, 6->7). Found 3 real issues blocking full coverage:
1. Case-sensitive script matching in skse_entry.cpp (lines 972, 983, 3897) and batch_validation.inl (lines 7, 14, 38) missed all static scripts because Caprica emits lowercase-initial identifiers (rustPortProbe, batchVM, batchCpp, batchRust) that Skyrim's BSFixedString interns first; 42 checks (A06, B01, C01-E04) bypassed the hook and ran on the VM.
2. RustValue in pex_translator.cpp (line 3464) only maps array members, rejecting scalar Auto-property backing member variables (ASSIGN ::Counter_var in BatchProperty), causing F01-RUST FALLBACK.
3. DispatchResumableCall in skse_entry.cpp deadlocked on F03-RUST (BatchReceiver(Self)): PhaseEBaselineQuest.OnInit -> BatchReceiver holds a recursive lock on Self; SetWaitingForLatent unlocks once, then DispatchMethodCall1 spawns a separate stack for GetCurrentStageID on Self which waits forever for the lock (Papyrus.0.log showed "Attempting to save callback that cannot be saved" during sr25_after). Blocked the remaining 53 checks (G01-G04, A08, H01, J01-J12, C08).
Paused editing per AGENTS.md; waiting for user decision on fixing and re-running vs. recording run1 findings and moving to the Rust-only runtime migration.

2026-12-30. User approved fixing all 3 bugs and re-testing:
1. Fixed case-insensitive script/function matching in src/plugin/skse_entry.cpp and src/plugin/batch_validation.inl (using EqualsIgnoreAsciiCase).
2. Added scalar member variable read/write support (tags 31..=35, Operand::Member) across rust_bridge.h, pex_translator.cpp, papyrus-ir, skyrim-ffi, and papyrus-wasm (matching guest_call.cpp host_read_member_* / host_write_member_* signatures), with Int/Float execution + boundary tests in tests/rust_bridge.cpp.
3. Fixed OnInit self-reentrant resumable deadlock and CALLPARENT (rk == 2) in src/plugin/skse_entry.cpp (DispatchResumableCall + ResumableCallbackFunctor + AbortResumableStack).
Full Windows just check passed (0 failures, 50 Python tests, all 6 native suites including CheckScalarMembers). Rebuilt rust-validation-plugin and deployed updated Skyrim-Wasm.dll to C:\Modding\MO2\mods\Skyrim WASM. Ready for user's run 2 launch.
