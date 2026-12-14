#!/bin/sh
set -eu

: "${1:?Supply the absolute path to the Phase C guest directory}"
: "${WASMTIME_ROOT:?Set WASMTIME_ROOT}"
: "${WASM3_ROOT:?Set WASM3_ROOT}"
: "${WIN_ROOT:?Set WIN_ROOT}"

cd "$(dirname "$0")"

export PYTHONPATH="../phase-c${PYTHONPATH:+:$PYTHONPATH}"
bin=build/linux/x86_64/release

xmake config -m release
xmake build -j 2

python3 -B - <<'PYTHON'
from pathlib import Path
import wasmtime

source = Path("loop.wat").read_text()
Path("build/loop.wasm").write_bytes(wasmtime.wat2wasm(source))
PYTHON

"$bin/interpreter" build/loop.wasm loop

for name in wat rust cpp assemblyscript
do
    guest="$1/$name.wasm"

    echo "Checking $name"
    python3 -B runtime.py "$guest"
    node engine.mjs "$guest"
    "$bin/interpreter" "$guest"
done

"$bin/benchmark" "$1" > build/measurements.csv
python3 -B ../phase-c/summarize.py build/measurements.csv

python3 -B ../phase-c/diagnostics.py "$1"
python3 -B ../phase-c/packages.py "$1"

xmake build windows

for file in extension.dll probe.exe wasmtime.dll
do
    objdump -f "build/windows/$file" | grep -F 'file format pei-x86-64'
done

objdump -p build/windows/extension.dll > build/exports.txt

for name in attach request finish detach
do
    grep -E "[[:space:]]$name$" build/exports.txt
done

cmp "$WIN_ROOT/lib/wasmtime.dll" build/windows/wasmtime.dll
