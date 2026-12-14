#!/bin/sh
set -eu

: "${1:?Supply a new output directory}"
: "${WASI_SDK_PATH:?Supply the absolute WASI SDK path}"

mkdir "$1"
out=$(realpath "$1")
cd "$(dirname "$0")"

cp guests/probe.* "$out/"
python3 -B bindings.py "$out"
python3 -c 'import wasmtime, pathlib, sys
folder = pathlib.Path(sys.argv[1])
source = (folder / "probe.wat").read_text()
(folder / "wat.wasm").write_bytes(wasmtime.wat2wasm(source))' "$out"

cd "$out"

rustc --edition 2021 --target wasm32-unknown-unknown --crate-type cdylib \
    -C opt-level=2 -C panic=abort -C strip=symbols probe.rs -o rust.wasm

"${ASC:-asc}" probe.ts --runtime stub --optimize --noAssert -o assemblyscript.wasm

compile_cpp() {
    "$WASI_SDK_PATH/bin/clang++" --target=wasm32-unknown-unknown -nostdlib -O2 \
        -Wl,--no-entry -Wl,--export=scalar -Wl,--export=batch -Wl,--export=begin \
        -Wl,--export=listen -Wl,--export=resume -Wl,--export=fault probe.cpp "$@"
}

compile_cpp -Wl,--strip-all -o cpp.wasm
compile_cpp -g -o debug.wasm
