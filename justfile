set shell := ["sh", "scripts/pwsh.sh"]
set windows-shell := ["powershell.exe", "-NoProfile", "-NonInteractive", "-File", "scripts/pwsh.ps1"]

# List developer commands.
default:
    @list

# Compile the release build.
build:
    @build

# Build and stage the mod in dist/.
dist:
    @dist

# Check formatting, tracked changes and available targets.
check:
    @check

# Format the project's justfile.
fmt:
    @fmt
