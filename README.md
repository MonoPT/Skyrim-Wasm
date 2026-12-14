# Skyrim-Wasm

No playable build is available yet.

## Developer commands

Install [just](https://just.systems/), Git and a POSIX shell. Run `just` in the repository root to list recipes.

| Command | Purpose |
| --- | --- |
| `just build` | Compile a release build in `build/`. |
| `just dist` | Build and stage the mod files in the Git-ignored `dist/` directory. |
| `just check` | Check recipe formatting and Git whitespace errors. Build and run tests when a CMake project exists. |
| `just fmt` | Format the justfile. |

Build and distribution require CMake, a compiler and project build targets. This checkout has no targets or mod files yet, so both commands currently exit with an error.
