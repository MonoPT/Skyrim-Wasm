# Show the available commands.
default:
    @just --list

# Compile the project in release mode.
build:
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release

# Stage the complete mod using the project's install rules.
dist: build
    cmake --install build --config Release --prefix "{{ justfile_directory() }}/dist"
    @test -s build/install_manifest.txt

# Check formatting and tracked edits, then compile and test available targets.
check:
    #!/bin/sh
    set -eu
    just --unstable --fmt --check
    git diff --check
    git diff --cached --check

    if [ -f CMakeLists.txt ]; then
        just build
        ctest --test-dir build -C Release --output-on-failure
    fi

# Format the project's justfile.
fmt:
    just --unstable --fmt
