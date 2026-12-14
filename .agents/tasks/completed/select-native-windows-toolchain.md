# Select the native Windows toolchain from just

Started 2026-12-14. The user authorized following Mirrorborn's Windows setup after Xmake auto-selected MSYS during D01. No prerequisite records; this change addresses the blocker in D01 and the uv migration.

## Work

- [x] Inspect Mirrorborn's build: `just configure` selects the Windows platform and MSVC; its Xmake project sets x64. No separate developer-shell launcher.
- [x] Select Windows x64 and MSVC explicitly in the Windows recipe. Let Xmake discover the installed Visual Studio C++ tools. Preserve Linux and cross-build behavior, and don't change packaging.
- [x] Update prerequisites and verify from the current terminal without entering a Visual Studio developer shell. Run doctor, setup, check and compatibility, inspect the runner and review the diff.

## Decisions and handoff

Updated the recipe, README, setup docs and CI. Reviewed the justfile; its existing dispatch and help still apply. Verified from the editor terminal without entering a developer shell. Xmake found Visual Studio 2022 x64 and built `build/bin/replay.exe`.

## Completion

Completed 2026-12-14. `just doctor`, `just setup`, `just check` and `just test-compatibility` exited 0. Native comparisons: Sum 324, Affine 2,002. Rechecked the build and compatibility in the x64 developer shell. Reviewed the diff, confirmed generated outputs are ignored and ran Git whitespace checks. No packaging or deployment. Linux and CI were not run locally.
