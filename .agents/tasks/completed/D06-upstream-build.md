# D06 · Build one unchanged OpenPapyrus target locally

Created 2026-12-14. Started 2026-12-14. Local Codex task. Run one task per session.

**Prerequisites** — D04. Use the existing i0-runtime blocker as the evidence log.

**Original outcome** — Produce one clean upstream build for the selected pair or identify its first reproducible blocker. No source patches.

**Accepted outcome** — The user chose to hook the shipped OpenPapyrus AE DLL from a separate plugin rather than require a local upstream rebuild. The shipped DLL is the unmodified baseline for D08.

**Read first** — docs/research/upstream/README.md, docs/research/experiments/openpapyrus-cross-build.md, docs/research/phase-e/README.md, upstream CMakePresets.json and local-env-TEMPLATE.cmake

## Work

- [x] Read AGENTS.md and applicable skills. Find prerequisite records by ID across .agents/tasks/. Confirm their evidence. Move this file to ongoing/ when assigned and record the start date.
- [x] Inspect an isolated OpenPapyrus checkout at 15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2 and alandtse/CommonLibSSE-NG at ea5d53a6422ac604d8dbfaf245c09775ea8a9445. Verify revisions and status before touching local settings.
- [x] Read upstream instructions. Run `cmake --list-presets` there. The documented presets target Linux cross-builds. Do not assume a native Windows preset exists. Use only a supported local environment matching the selected runtime.
- [ ] If that path exists, configure in a fresh build directory with the actual SDK, CRT, vcpkg and CommonLib paths. Build the unchanged target. Keep upstream CMake separate from this project's Xmake.
- [x] If the path is unsupported or clang-cl rejects -fwrapv under /WX, record the command, versions and exact error. Stop and ask the user before changing flags, creating another preset or switching build strategy.
- [ ] Record the DLL hash and verify the working tree has no tracked changes. Do not install the result.
- [ ] Review the diff and run affected checks. Preserve unrelated work. Do not stage a mod or write to MO2.

## Progress

- 2026-12-14: Confirmed D04 selected Steam Skyrim `1.6.1170.0` and SKSE `2.2.6` (AE, below 1.7). Reviewed the upstream source map and earlier Linux build evidence. Local host is Windows; CMake is 4.5.1 and Git is 2.56.1.windows.1. Skyrim-Wasm is at `c060ef60fddeebfc20b7fb1e4b5dfb178c133bda` plus existing changes. Verified that the isolation directory is ignored.
- Fetched detached checkouts of OpenPapyrus `15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2` and alandtse/CommonLibSSE-NG `ea5d53a6422ac604d8dbfaf245c09775ea8a9445` in ignored `build/`. `git rev-parse HEAD` matched each pin and `git status --short` was empty in both before inspection. No local settings were created or changed.
- Ran `cmake --list-presets` with CMake 4.5.1 in the OpenPapyrus checkout on Windows. It exited 0 and listed only `build-debug-linux-se`, `build-relwithdebinfo-linux-flatrim` and `build-relwithdebinfo-linux-vr`. The SE preset disables AE; the VR preset also disables AE. The flatrim preset leaves AE enabled but chainloads `linux-cross-compile/toolchain-linux-clangcl.cmake` through vcpkg. The local settings template explicitly documents Linux cross-compilation and its LLVM MinGW and xwin SDK/CRT paths. No native Windows preset or documented native path was found.

## Decisions and handoff

Blocked 2026-12-14 before configuration: the pinned upstream tree lacks a documented native Windows path for the selected AE runtime. No configure or compiler error was produced locally. The earlier Linux clang-cl 19.1.7 `-fwrapv` error under `/WX` remains historical evidence and was not reproduced here.

Resumed 2026-12-14 after the user chose a native Windows build attempt. Confirmed clang-cl/lld-link 23.1.7, Ninja 1.13.2, Visual Studio 2022 x64 tools 14.44.35207, Windows SDK 10.0.26100.0, and a working vcpkg executable/toolchain (2026-11-30). Added only an ignored `local-env.cmake` to point to the pinned CommonLib checkout. Ran the native configuration below.

Native configure command, from the isolated OpenPapyrus checkout in a Visual Studio 2022 x64 developer shell (the path variables stand for the local vcpkg toolchain and `lld-link`; the common flags are the upstream Win32/Unicode defines plus `compiler-linux-clangcl` flags, unchanged):

```text
cmake -S . -B ../windows-native -G Ninja --toolchain <vcpkg-toolchain> -DVCPKG_TARGET_TRIPLET=x64-windows -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_LINKER=<lld-link> -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DCMAKE_CXX_FLAGS="<common-flags>" -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="/Zi /O2 /Ob2 /DNDEBUG -flto=thin" -DENABLE_SKYRIM_SE=ON -DENABLE_SKYRIM_AE=ON -DENABLE_SKYRIM_VR=OFF
```

The manifest dependencies installed successfully. CMake accepted clang-cl 23.1.7 for C++ with the original `-fwrapv` and `/WX`, then stopped with exit 1 when CommonLibSSE-NG enabled C at `CMakeLists.txt:149`. The C compiler was detected as Clang 23.1.7 with a GNU-like command line. CMake reported: `The current configuration uses the Clang compiler tool with mixed frontend variants, both the GNU and in MSVC CL like variants. This is not supported.` The guarded build command did not run.

The first native configuration was blocked on 2026-12-14. No upstream source, preset or manifest was edited and no DLL was produced. The user authorized retrying in a fresh build directory with `-DCMAKE_C_COMPILER=clang-cl` as well as `-DCMAKE_CXX_COMPILER=clang-cl`. Rechecked both pinned revisions and clean status before retrying.

The retry used the same configure flags and native tools as above, plus `-DCMAKE_C_COMPILER=clang-cl`, with `-B ../windows-native-clangcl`. CMake configured and generated successfully. `cmake --build ../windows-native-clangcl --target OpenPapyrus` then exited 1 during source compilation. Representative diagnostics from the pinned headers and sources:

- `src/engine/BSScript/Internal/CodeTasklet.cpp:38`: no member `GetHandlePolicy` in `RE::BSScript::IObjectHandlePolicy`.
- `src/engine/BSScript/Internal/CodeTasklet.cpp:1539`: no member `LookupMemberVariable` in `RE::BSScript::ObjectTypeInfo`.
- `src/engine/BSScript/Internal/VirtualMachine.cpp:967,976`: `IForEachScriptObjectFunctor::Visit` expects one argument in CommonLib; OpenPapyrus passes two.

Blocked 2026-12-14 on an API mismatch between the pinned revisions. The user authorized read-only upstream history research without changing either checkout:

- OpenPapyrus references alandtse's `ng` build guide, not a CommonLib commit pin. Its [CLIB-NG rebase commit `442c65c`](https://github.com/Nightfallstorm/OpenPapyrus/commit/442c65c126cbc31c227f6ebe37c8a01a1a9212) also does not identify a revision. The newer OpenPapyrus `main` tip `f922aa9` changes only hooks, not the CommonLib dependency or these call sites.
- The [OpenPapyrus change `67a25f4`](https://github.com/Nightfallstorm/OpenPapyrus/commit/67a25f4da66433798996ac2806638e85801d9f83) immediately before 1.0.2 explicitly adds the `diskLoaded` argument to `Visit`. The alandtse declaration introduced in [PR 539](https://github.com/alandtse/CommonLibSSE-NG/pull/539) and the Nightfallstorm `feat/IForEachScriptObjectFunctor` branch still declare `Visit(Object*)`.
- Used separate bare repositories under ignored `build/` to inspect alandtse `ng` history and 48 public branch tips (alandtse `ng` plus the author's fork). None of the checked headers declared the missing helpers or the required two-argument `Visit`. This bounded search does not rule out an unpublished revision or a ref not checked. Reconfirmed both original checkout revisions and clean status. No build was rerun.

Follow-up 2026-12-14: checked the [author's public repository listing](https://github.com/Nightfallstorm?tab=repositories) and GitHub API. The profile lists one relevant fork, `Nightfallstorm/CommonLibSSE` (from `powerof3/CommonLibSSE`), last pushed December 4 UTC. Its default `dev` tip is from 2023; its `ng` tip is `9955ae3b` (CommonLib 16.4.0, November 12). The repository's five public PR heads and the focused alandtse PR heads [539](https://github.com/alandtse/CommonLibSSE-NG/pull/539), [541](https://github.com/alandtse/CommonLibSSE-NG/pull/541) and [556](https://github.com/alandtse/CommonLibSSE-NG/pull/556) do not supply the missing APIs. OpenPapyrus has no public GitHub release or Actions artifact listed.

The call-site history provides separate clues: OpenPapyrus `6cb1c61` already calls the `ObjectTypeInfo` helpers in November; `eeb8a99` changes `Object::ObjectHandleRef::GetHandlePolicy` to `IObjectHandlePolicy::GetHandlePolicy`; `67a25f4` adds the second `Visit` argument on December 14, after the last public author-fork push. The evidence supports a working dependency tree with additional changes, but does not identify its commit or prove it was never published elsewhere. No maintainer contact was requested or made.

Shipped-binary evidence (read-only, 2026-12-14): inspected the user-provided AE and VR bundles with LLVM 23.1.7. Both report `1.0.2.0`; each x64 DLL references the corresponding PDB by matching CodeView GUID and age. The AE PDB contains CommonLib object records for `ObjectTypeInfo.cpp` and `IObjectHandlePolicy.cpp` and symbols for `GetHandlePolicy`, `LookupMemberVariable`, `LookupMemberFunction`, `LookupStaticFunction` and `GetPropertyInfo`. The `IForEachScriptObjectFunctor` class records in both PDBs are forward declarations only. Neither PDB has a named source-server or Source Link stream. No DLL was loaded.

The AE PDB source checksums match the pinned OpenPapyrus source for `CodeTasklet.cpp` and `VirtualMachine.cpp`. For CommonLib, 62 of 71 recorded source paths match pinned alandtse `ng` `ea5d53a6` after accounting for LF/CRLF, compared with 23 of 61 available paths at the author's public `ng` tip. The checked December 5 and December 9 snapshots of alandtse `ng` also match 62 of 71, so this does not establish an exact base commit. `IObjectHandlePolicy.h`, `ObjectTypeInfo.h` and `ObjectTypeInfo.cpp` did not match any versions checked in the fetched public history. The nine differing paths at `ea5d53a6` are `include/RE/I/IFuncCallQuery.h`, `include/RE/I/IObjectHandlePolicy.h`, `include/RE/I/IVirtualMachine.h`, `include/RE/L/LinkContext.h`, `include/RE/M/MemoryManager.h`, `include/RE/O/ObjectTypeInfo.h`, `include/RE/U/UnlinkedTypes.h`, `src/RE/O/Object.cpp`, and `src/RE/O/ObjectTypeInfo.cpp`. These are checksum differences, not an exhaustive source patch list.

User decision, 2026-12-14: close D06 and target the shipped AE DLL for the hook. Do not pursue the CommonLib reconstruction as a prerequisite. The PDB remains evidence for checking the binary hook target and calling convention; it does not replace dependency source. Both source checkouts were rechecked as clean, raw dumps stayed under ignored `build/`, and no DLL was locally linked or installed.

If blocked, record the exact missing dependency or failed check, move this file to blocked/ and tell the user. Ask before changing behavior or adding a workaround. Keep private paths, credentials, binaries and raw logs out of Git.

Update i0-runtime with build evidence only. D08 still requires a user-authorized isolated launch.

## Completion

Closed 2026-12-14 by user decision. The unchanged local build did not succeed: native configure passed, then OpenPapyrus compilation failed against the pinned CommonLib API. The inability to reproduce the upstream source build remains recorded in this task and `i0-runtime.md`.

D08 baseline: shipped x64 `OpenPapyrus.dll` (AE) `1.0.2.0`, SHA-256 `04c5b221dee9fc7229d47db7dc1c85dc2c83accace16dc74c9e206c7e626cc16`. The matching PDB has GUID `AFE9E726-DCB4-2205-4C4C-44205044422E`, age 1, and SHA-256 `d7a8b04b924eb18a23f91be28c0ac96f3638bc24876e4d1ae6966077e91808a9`. The intended game pair is Steam Skyrim `1.6.1170.0` and SKSE `2.2.6`. Verify the effective DLL hash and obtain authorization for the isolated launch before proceeding. No in-game result or hook compatibility has been verified.
