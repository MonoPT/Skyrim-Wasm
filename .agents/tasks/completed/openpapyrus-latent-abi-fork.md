# Fork OpenPapyrus locally and add latent-wait C ABI

- Started: 2026-12-19 / Last updated: 2026-12-19
- Requested outcome and acceptance criteria:
  - Fork the current local OpenPapyrus checkout (`build/d06-upstream/OpenPapyrus`, `1551112 chore: 1.0.2`) and add clean C ABI exports:
    - `OpenPapyrus_SetWaitingForLatent(void* vm, uint32_t stackID)`
    - `OpenPapyrus_LeaveWaitingForLatent(void* vm, uint32_t stackID)`
  - Build the forked `OpenPapyrus.dll` using OpenPapyrus's own CMake preset.
  - Update Skyrim-Wasm's `openpapyrus_abi.h` and `skse_entry.cpp` to call those exports instead of mutating `waitingLatentReturns` across DLL boundaries.
- Established behavior to preserve:
  - Keep Skyrim-Wasm standalone suite (`just check`) usable without Skyrim.
  - Keep upstream OpenPapyrus CMake instructions separate from `xmake.lua`.
- Explicit exclusions and dependencies:
  - User explicitly chose forking the current local checkout (`1.0.2`, `1551112`) on 2026-12-19.
- Relevant files and evidence:
  - `build/d06-upstream/OpenPapyrus/`
  - `src/plugin/openpapyrus_abi.h`
  - `src/plugin/skse_entry.cpp`

## Work

- [x] Record baseline and scope
- [x] Inspect OpenPapyrus CMake build and existing exports
- [x] Fork OpenPapyrus `1.1.2` into `vendor/openpapyrus/` (monorepo) with `OpenPapyrus_SetWaitingForLatent` and `OpenPapyrus_LeaveWaitingForLatent`
- [x] Build `OpenPapyrus.dll` statically against `fmt:x64-windows-static-md` and `spdlog[core,fmt,tz-offset,wchar]:x64-windows-static-md` (no `spdlog.dll`/`fmt.dll` imports) and capture SHA-256 (`1b95a13f6dc350a4de1be8ab6a05e33743a218e55b6b72fbb456151a8feaf792`) + RVAs
- [x] Update `openpapyrus_abi.h` and `skse_entry.cpp` (5-param `AttemptFunctionReturn`, `GetProcAddress` latent-wait exports)
- [x] Verify `just fmt`, `just check` (`4/4` C++ tests, `17/17` Python tests), `just dist`, `just deploy`
- [x] Verify in-game (no SKSE `0000007E`, no crash on load, instant `VM is freezing...` -> `VM is frozen` on save/exit)

## Decisions and handoff

- User requested keeping everything in this monorepo (`vendor/openpapyrus/`) and rejected copying `spdlog.dll`/`fmt.dll` next to `SkyrimSE.exe`. Reverted that copy and relinked `OpenPapyrus.dll` statically against `fmt:x64-windows-static-md` and `spdlog[core,fmt,tz-offset,wchar]:x64-windows-static-md`.
- Verified via `llvm-readobj --coff-imports` that `OpenPapyrus.dll` imports only Windows system and MSVC CRT DLLs (no `spdlog.dll` or `fmt.dll`), and via `llvm-readobj --coff-exports` that `OpenPapyrus_SetWaitingForLatent` and `OpenPapyrus_LeaveWaitingForLatent` are exported.
- Deployed `OpenPapyrus.dll`, `OpenPapyrus.pdb`, `Skyrim-Wasm.dll`, `skyrim-wasm-guest.wasm`, and `wasmtime.dll` to `C:\Modding\MO2\mods\Skyrim WASM\SKSE\Plugins\`; deleted `spdlog.dll` and `fmt.dll` from the MO2 folder.
- Verified in-game (2026-12-19): all 3 VM freezes in `Papyrus.0.log` (`01:08:18AM`, `01:08:22AM`, `01:08:26AM`) completed within the same second with zero `timed out` messages; `skyrimwasm.log` showed zero `latent`, `abort`, `fail`, `error`, `mismatch`, or `timeout` lines.

## Completion

- Completed: 2026-12-19
- Checks: `just fmt`, `just check` (`4/4` C++ tests, `17/17` Python tests, `clang-tidy` 0 user-code warnings), `just dist`, `just deploy`, `llvm-readobj` imports/exports, in-game `Papyrus.0.log` + `skyrimwasm.log`.
- Next step: Return to `.agents/tasks/ongoing/bench-minimal-skyrim-workloads.md` (fix `PropReadWriteLoop` self-deadlock on locked `Self`, recompile, and run WASM ON vs. OpenPapyrus baseline).
