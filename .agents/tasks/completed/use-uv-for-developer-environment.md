# Use uv for the standalone Python environment

Started 2026-12-14. The user authorized switching the project to uv and a virtual environment after D01 found a broken Python Store alias.

## Work

- [x] Review the existing recipe, supported platforms, lock file and CI. The current bootstrap uses Python from PATH, `venv` and pip. Windows has uv 0.13.9 and uv can discover an installed Python 3.12.
- [x] Use uv to create `.tools/dev` with Python 3.12, matching the existing CI version, and install the same hash-verified wheels. Keep callers in that environment. Keep native downloads, launchers and mod packaging unchanged.
- [x] Update prerequisites in the README, setup guide, recipe help and CI.
- [x] Verify first use, cached use and failure propagation on Windows. Run `just doctor`, `just setup`, `just check` and `just test-compatibility` in the x64 developer shell. Review the diff and report unavailable checks.

## Decisions and handoff

Keep this change separate from the D01 baseline record. Updated the recipe, docs and CI; verified the pinned `setup-uv` action revision and its inputs against upstream. In the Windows x64 developer shell, `just doctor` and `just setup` exited 0. First setup created `.tools/dev` with uv 0.13.9 and CPython 3.12.16 and installed all four pinned wheels. `just check` reused the environment and reached the C++ build after formatting and lint checks. Xmake selected `msys (x64)` and compilation stopped at `tools/replay.cpp:10` because `wasmtime.h` was not found. The recipe reported exit -1. No build configuration change was made.

Resolved 2026-12-14 by the user-authorized follow-up matching Mirrorborn's Windows x64/MSVC selection. `just check` and `just test-compatibility` passed in the editor terminal and in the x64 Visual Studio developer shell. The cached venv was reused on subsequent recipes. An inspection of a nonexistent PEX file failed with exit 1, confirming that failures from the venv propagate through just.

## Completion

Completed 2026-12-14. The Windows recipes and Git whitespace checks passed. Linux and CI were not run locally.
