# Skyrim-Wasm

No playable build is available yet.

## Developer commands

Install [just](https://just.systems/) and Git. Run `just` in the repository root on Windows or Linux to list recipes.

The recipes use PowerShell 7 from PATH. If it is missing, the first run downloads PowerShell 7.7.1 from Microsoft, checks its SHA-256 hash and caches it in `.tools/` for this checkout. Automatic downloads support x64 and ARM64. No administrator access or PATH changes are required.

- Windows requires Windows PowerShell 5.1 with local scripts allowed.
- Linux requires a POSIX shell, curl, tar, gzip, GNU coreutils and [PowerShell runtime dependencies](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-linux).

| Command | Purpose |
| --- | --- |
| `just build` | Compile a release build in `build/`. |
| `just dist` | Build and stage the mod files in the Git-ignored `dist/` directory. |
| `just check` | Check recipe formatting and Git whitespace errors. Build and run tests when an Xmake project exists. |
| `just fmt` | Format the justfile. |

Build and distribution require [Xmake](https://xmake.io/), a compiler and project build targets. This checkout has no targets or mod files yet, so both commands currently exit with an error.

## License

Skyrim-Wasm uses the [GNU General Public License, version 3](LICENSE).
