# G11 · CommonLibSSE-NG adoption and multi-runtime support

- **Priority:** Open Phase E gate (`G11`)
- **Started / last updated:** 2026-12-16 (blocked on SE 1.5.97 / 1.7.104 binaries)
- **Requested outcome and acceptance criteria:**
  - Integrate pinned `alandtse/CommonLibSSE-NG` (`ea5d53a6422ac604d8dbfaf245c09775ea8a9445`) into the Windows plugin build.
  - Migrate `Skyrim-Wasm.dll` (`SKSEPlugin_Version`, `REL::RelocationID`, `RE::TESForm::LookupByID`, `RE::TESGlobal`) from manual Address Library / SKSE ABI stubs to `CommonLibSSE-NG`, preserving all AE `1.6.1170` / SKSE `2.2.6` / OpenPapyrus AE `1.1.0` behavior.
  - Keep standalone tests (`just fmt`, `just check`), `just dist`, and `skse-loader-test` passing.
  - Document SE `1.5.97` / `1.7.104` runtime verification as blocked until matching Skyrim + `OpenPapyrus.dll` binaries are available.
- **Established behavior to preserve:**
  - All existing `G01–G10`, `G12`, `S6`, and `S8` paths continue working on AE `1.6.1170`.

## Work

- [x] Check `CommonLibSSE-NG` build/dependency integration options (`commonlibsse-ng v3.7.0` in `xmake-repo`).
- [x] Integrate `CommonLibSSE-NG` into the `skyrim-wasm-plugin` build (`xmake.lua`, `scripts/recipes.ps1` `-y` on `xmake config`).
- [x] Migrate `skse_entry.cpp` (`SKSEPluginInfo`, `SKSE::Init`, `RE::TESForm::LookupByID<RE::TESGlobal>`) and `tests/skse_loader.cpp` to `CommonLibSSE-NG`.
- [x] Verify AE `1.6.1170` startup with the `CommonLibSSE-NG` build (`skyrimwasm.log` confirmed `PostLoad`, Wasmtime + Rust guest init, hook installation, and `LoadGame` durable task restore; `Nested(16)` returned `1` only because `Probe.pex` was not in MO2 `Scripts/`).
- [ ] Verify SE `1.5.97` (`SKSE 2.0.20`) and `1.7.104` (`SKSE 2.3.1`) launches once matching Skyrim + `OpenPapyrus.dll` binaries are available.

## Decisions and handoff

- User decision (2026-12-16): Proceed with Option A — integrate `CommonLibSSE-NG` now on AE `1.6.1170` and leave SE/GOG runtime launches for when those binaries are available.
- Progress, blockers, remaining work and next action: `CommonLibSSE-NG v3.7.0` integration is complete and verified offline (`just fmt`, `just check`, `just dist`, `skse-loader-test`) and at AE `1.6.1170` startup. Blocked on SE `1.5.97` / `1.7.104` Skyrim + matching `OpenPapyrus.dll` binaries for multi-runtime verification.

## Completion

- Checks, results and limitations:
- Outcome and completion date:
