#!/bin/sh
# Linux-only research harness. Never install these fixtures into the game.
set -eu
cd "$(dirname "$0")"
: "${WASMTIME_ROOT:?Set WASMTIME_ROOT to the extracted Linux C API directory}"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

compile() {
    g++ -std=c++20 -O2 "$@" -I"$WASMTIME_ROOT/include" \
        -L"$WASMTIME_ROOT/lib" -Wl,-rpath,"$WASMTIME_ROOT/lib" \
        -lwasmtime -pthread -ldl
}

compile scheduler.cpp -o "$out/scheduler"
compile fairness.cpp -o "$out/fairness"
rustc --edition 2021 --crate-type staticlib -O -C panic=unwind bridge.rs -o "$out/libbridge.a"
compile bridge.cpp "$out/libbridge.a" -o "$out/bridge"
timeout 30 "$out/bridge" >&2
timeout 30 "$out/fairness" >&2
timeout 30 python3 checkpoint.py >&2
timeout 30 python3 isolation.py >&2

echo 'run,count,pool,touch,round,base_kib,active_kib,after_kib,virtual_kib,setup_us,cancel_us,drain_us,resume50_us,resume99_us'
for run in 1 2 3; do
    for count in 16 128 512 2048; do
        for pool in 0 1; do
            for touch in 0 1; do
                timeout 30 "$out/scheduler" "$count" "$pool" "$touch" > "$out/rows"
                sed "s/^/$run,/" "$out/rows"
            done
        done
    done
done
