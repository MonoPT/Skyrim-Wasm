# SR01 · Call the Rust compiler from C++

Queued 2026-12-30. See the [shared Rust proposal](../../../docs/proposals/shared-rust.md).

- Dependency — Existing Xmake and Cargo toolchains
- Preserve the existing plugin behavior and standalone checks. Exclude unrelated backend changes.

## Work

- [x] Compile a self-authored integer addition through a Rust API and the C bridge. Run both modules under the existing Wasmtime host.
- [ ] Compare with the interpreter, reject malformed operands and mismatched ABI versions, and check result cleanup. Verify standalone Linux and Windows x64 plugin linkage and a controlled in-game call.
- [x] Review the diff and record evidence and limitations.

## Decisions and handoff

Started 2026-12-30. Baseline uses the C++ translator. First build the Rust bridge.

The unchanged translator-tests baseline fails on GCC at tests/translator.cpp:1222 and other std::memcpy sites. Awaiting a decision on adding the missing standard headers. The initial Rust workspace, scalar compiler and by-value C ABI are local. C++ integration and PEX remain pending.

Verified cargo test --workspace --locked on Linux. Both signed_constants_validate and bridge_matches_direct_compilation passed. Planning commit 0d14198 verified on origin.

2026-12-30. All batches moved to rust-port per user request. Continue independent integration tests while the existing translator test header decision stays open. V1 uses a bounded by-value module with no heap ownership across the ABI.

2026-12-30. User explicitly approved direct cstring includes in both files on rust-port. Added in an isolated commit. Running bridge tests.

Linux bridge passed Xmake and Wasmtime comparisons against C++ on 0, 49, -10 and INT_MIN, including truncated input, mismatched type and ABI rejection. Standalone translator suite passed after abfbbf0. Windows x64, interpreter trace and in-game verification remain open. Next run the opt-in probe following docs/development/setup.md.

2026-12-30. User explicitly deferred in-game testing. Added dedicated Windows preparation recipe, caller, restricted INI, completion logging and paired log checker. Three synthetic tests passed. Windows build, deployment and live capture remain deferred. See docs/development/rust-probe.md.
