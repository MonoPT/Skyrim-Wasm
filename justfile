# Show the available commands.
default:
    @just --list

# Compile the project in release mode.
build:
    #!/bin/sh
    set -eu

    if [ ! -f xmake.lua ]; then
        echo "No xmake.lua yet. This checkout has no build targets." >&2
        exit 1
    fi

    xmake config -m release -o build
    xmake build

# Stage the complete mod using the project's install rules.
dist: build
    #!/bin/sh
    set -eu
    xmake install -o "$PWD/dist"
    test -d dist
    test -n "$(find dist -type f -print -quit)"

# Check formatting and tracked edits, then compile and test available targets.
check:
    #!/bin/sh
    set -eu
    just --unstable --fmt --check
    git diff --check
    git diff --cached --check

    if [ -f xmake.lua ]; then
        just build
        xmake test
    fi

# Format the project's justfile.
fmt:
    just --unstable --fmt
