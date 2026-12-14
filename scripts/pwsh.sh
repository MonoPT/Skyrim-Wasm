#!/bin/sh
set -eu

if command -v pwsh >/dev/null && pwsh -NoProfile -NonInteractive -Command 'exit [int]($PSVersionTable.PSVersion.Major -ne 7)'; then
    exec pwsh -NoProfile -NonInteractive -File scripts/recipes.ps1 "$1"
fi

version=7.7.1
case "$(uname -m)" in
    x86_64)
        arch=x64
        digest=a65a8c81e51dbc4d4f492c737b0a0c635444107748bfb470b04819932dde79eb
        ;;
    aarch64)
        arch=arm64
        digest=e406d329edfec0a7c14b97acfce69c58365a4c709c8b682f1b4f71c0988d8ea1
        ;;
    *)
        echo "Install PowerShell 7 for this architecture." >&2
        exit 1
        ;;
esac

runtime=".tools/pwsh-$version-linux-$arch"
if [ ! -x "$runtime/pwsh" ]; then
    mkdir -p .tools
    temp=$(mktemp -d .tools/download.XXXXXXXX)
    trap 'rm -rf "$temp"' EXIT
    archive="powershell-$version-linux-$arch.tar.gz"
    curl -fsSL --retry 2 "https://github.com/PowerShell/PowerShell/releases/download/v$version/$archive" -o "$temp/archive"
    printf '%s  %s\n' "$digest" "$temp/archive" | sha256sum -c -
    mkdir "$temp/runtime"
    tar -xzf "$temp/archive" -C "$temp/runtime"
    chmod +x "$temp/runtime/pwsh"
    mv -T "$temp/runtime" "$runtime"
fi

"$runtime/pwsh" -NoProfile -NonInteractive -File scripts/recipes.ps1 "$1"
