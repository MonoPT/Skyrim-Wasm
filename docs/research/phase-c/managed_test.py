"""Separate .NET console test. WASI gets no preopened directories or inherited environment."""

from pathlib import Path
import sys

import wasmtime as wasm

from host import sum_range


path = Path(sys.argv[1])
engine = wasm.Engine()
module = wasm.Module.from_file(engine, str(path))

print("C# bytes", path.stat().st_size, "imports", len(module.imports))

store = wasm.Store(engine)
store.set_wasi(wasm.WasiConfig())

linker = wasm.Linker(engine)
linker.define_wasi()
calls = []


def receive(first, count):
    calls.append((first, count))

    return sum_range(first, count)


signature = wasm.FuncType([wasm.ValType.i32(), wasm.ValType.i32()], [wasm.ValType.i32()])
linker.define_func("probe_v1", "sum_range", signature, receive)

instance = linker.instantiate(store, module)

try:
    instance.exports(store)["_start"](store)
except wasm.ExitTrap as exit_status:
    assert exit_status.code == 0

assert calls == [(1, 16)]

print("C# host call passed.")
