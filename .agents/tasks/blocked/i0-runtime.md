# I0 build and launch

Blocked 2026-12-14. See docs/research/upstream/README.md. The Linux host lacks the cross-build tools on PATH. No target game session was available. Next, confirm the installed executable and matching SKSE, build unchanged upstream and capture startup, baseline caller and save/load evidence. No runtime pair has been validated.

Update 2026-12-14. CMake and Ninja ran in an isolated tool directory. Configuration still needs vcpkg, clang-cl and the Windows toolchain. See docs/research/experiments/openpapyrus-cross-build.md.

Update 2026-12-14. The pinned vcpkg toolchain now loads with manifest installation disabled for diagnosis. All three upstream presets failed compiler detection under clang-cl 19.1.7 because /WX makes the unrecognized -fwrapv flag fatal. No upstream files changed. See docs/research/phase-e/README.md for the diagnostic, remaining Windows dependencies and baseline scripts. Resolve the compiler configuration with the user before changing flags.
