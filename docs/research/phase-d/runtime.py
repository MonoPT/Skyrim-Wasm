from pathlib import Path
import sys

import wasmtime

from host import Host


if not __debug__:
    raise RuntimeError("Run with Python assertions enabled")

host = Host(Path(sys.argv[1]))

for count in range(-1, 258):
    expected = count * (count + 1) // 2 if 0 <= count <= 256 else -1

    assert host.call("scalar", count) == expected
    assert host.call("batch", count) == expected

try:
    host.call("fault")
except wasmtime.Trap as trap:
    assert trap.trap_code == wasmtime.TrapCode.UNREACHABLE
else:
    raise AssertionError("Expected an unreachable trap")

print("Wasmtime reads and trap passed.")
