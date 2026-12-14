#!/bin/sh
# Linux-only experiment. Keep generated binaries and measurements outside the source tree.
set -eu

: "${WASMTIME_ROOT:?Set WASMTIME_ROOT to the absolute C API directory}"
: "${1:?Supply a new output directory}"

if [ -e "$1" ]; then
    echo "Choose a new directory for the results." >&2
    exit 1
fi

mkdir -p "$1"
output=$(realpath "$1")
cd "$(dirname "$0")"

python3 -B verify.py >&2
python3 -B artifacts.py >&2
python3 -B prepare.py "$output" > "$output/preparation.csv"

g++ -std=c++20 -g -O2 benchmark.cpp -I"$WASMTIME_ROOT/include" \
    -L"$WASMTIME_ROOT/lib" -Wl,-rpath,"$WASMTIME_ROOT/lib" \
    -lwasmtime -o "$output/benchmark"

g++ -std=c++20 -g -O2 boundary.cpp -I"$WASMTIME_ROOT/include" \
    -L"$WASMTIME_ROOT/lib" -Wl,-rpath,"$WASMTIME_ROOT/lib" \
    -lwasmtime -o "$output/boundary"

cd "$output"
timeout 60 ./benchmark > timing.csv
timeout 60 ./boundary > boundary.csv
