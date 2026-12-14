#!/bin/sh
set -eu

: "${1:?Supply a new output directory}"
: "${WIN_ROOT:?Set WIN_ROOT to the Wasmtime Windows C API root}"
: "${CAPRICA:?Set CAPRICA to the absolute path to Caprica.exe}"
: "${WINE:=wine}"

mkdir "$1"
out=$(realpath "$1")
cd "$(dirname "$0")"
source_dir=$PWD

cp ../phase-b/Probe.psc ../phase-b/Probe.flg PhaseEControl.psc PhaseECaller.psc "$out/"
cp "$WIN_ROOT/lib/wasmtime.dll" "$out/"

zig c++ -target x86_64-windows-gnu -O2 -std=c++20 -shared \
    ../phase-c/extension.cpp -o "$out/extension.dll"

zig cc -target x86_64-windows-gnu -O2 -Wall -I"$WIN_ROOT/include" \
    replay.c "$WIN_ROOT/lib/wasmtime.dll.lib" "$out/extension.lib" -o "$out/replay.exe"

cd "$out"

for script in Probe PhaseEControl PhaseECaller
do
    timeout 60 "$WINE" "$CAPRICA" -g skyrim -f Probe.flg --enable-debug-info=0 "$script.psc"
done

export PYTHONPATH="$source_dir/../phase-b${PYTHONPATH:+:$PYTHONPATH}"
python3 -B "$source_dir/prepare.py" "$out"

timeout 60 "$WINE" replay.exe
sha256sum Affine.wasm > guest.sha256
timeout 60 "$WINE" replay.exe save

sha256sum -c guest.sha256

timeout 60 "$WINE" replay.exe restore > restored.txt
grep -F 'Affine(16) returned 41. Simulated caller returned 42.' restored.txt

printf '2 Affine 16\n' > pending.txt

if timeout 60 "$WINE" replay.exe restore > rejected.txt 2>&1
then
    echo "Unexpected acceptance of schema 2" >&2
    exit 1
else
    status=$?
    test "$status" -eq 1
    grep -F 'unexpected checkpoint' rejected.txt
fi
