# I0 build and launch

Blocked 2026-12-14. See docs/research/upstream/README.md. The Linux host lacks the cross-build tools on PATH. No target game session was available. Next, confirm the installed executable and matching SKSE, build unchanged upstream and capture startup, baseline caller and save/load evidence. No runtime pair has been validated.

Update 2026-12-14. CMake and Ninja ran in an isolated tool directory. Configuration still needs vcpkg, clang-cl and the Windows toolchain. See docs/research/experiments/openpapyrus-cross-build.md.
