import ctypes
import json
from pathlib import Path
import subprocess
import sys

from host import GUESTS, Host, restore


Integer = ctypes.c_int32
Begin = ctypes.CFUNCTYPE(Integer, Integer)
Complete = ctypes.CFUNCTYPE(Integer, Integer, Integer)


class Extension(ctypes.Structure):
    _fields_ = [
        ("version", ctypes.c_uint32),
        ("size", ctypes.c_uint32),
        ("begin", Begin),
        ("complete", Complete),
    ]


def exercise_extension(library, host):
    library.attach.argtypes = [ctypes.POINTER(Extension)]
    library.attach.restype = ctypes.c_bool
    library.detach.restype = None

    def begin(handle):
        return host.call("begin", handle)

    def complete(generation, ticket):
        result = host.deliver(generation, ticket, "read", 2, 40)

        return -1 if result is None else result

    table = Extension(2, ctypes.sizeof(Extension), Begin(begin), Complete(complete))

    assert library.request(2) == -1
    assert not library.attach(table)

    table.version = 1
    table.size -= 1
    assert not library.attach(table)

    table.size += 1
    assert library.attach(table)
    assert not library.attach(table)

    ticket = library.request(2)
    assert ticket > 0
    assert library.finish(0, ticket) == -1
    assert library.finish(1, ticket) == 42
    assert library.finish(1, ticket) == -1

    cancelled = library.request(2)
    assert cancelled in host.pending

    host.pending.clear()
    library.detach()

    assert library.finish(1, cancelled) == -1
    assert library.request(2) == -1


def exercise_guest(module, library):
    host = Host(module)

    for count in [-1, 0, 1, 16, 256, 257]:
        expected = count * (count + 1) // 2 if 0 <= count <= 256 else -1

        assert host.call("scalar", count) == expected
        assert host.call("batch", count) == expected

    assert host.call("begin", 0) == -1
    assert host.call("listen", 8) == -1

    event = host.call("listen", 7)
    read = host.call("begin", 2)

    assert host.call("begin", 1) == -2
    assert host.deliver(1, event, "event", 6, 40) is None
    assert host.deliver(1, event, "event", 7, 40) == 42
    assert host.deliver(1, event, "event", 7, 40) is None
    assert host.deliver(1, read, "read", 2, 40) == 42

    exercise_extension(library, host)

    ticket = host.call("begin", 2)
    kind, handle = host.pending[ticket]
    assert kind == "read"

    record = {
        "stage": "waiting",
        "schema": 1,
        "digest": host.digest,
        "generation": host.generation,
        "handle": handle,
        "saved": 40,
    }

    for change in [{"schema": 2}, {"digest": ""}, {"stage": "done"}, {"handle": 0}]:
        try:
            restore(module, record | change)
        except ValueError:
            continue

        raise AssertionError(change)

    checkpoint = module.with_suffix(".json")
    checkpoint.write_text(json.dumps(record))

    subprocess.run([sys.executable, "-B", __file__, module, checkpoint], check=True)

    print(module.name, "passed")


if len(sys.argv) == 3:
    checkpoint = json.loads(Path(sys.argv[2]).read_text())
    assert restore(Path(sys.argv[1]), checkpoint) == 42
else:
    folder = Path(sys.argv[1]).resolve()
    library = ctypes.CDLL(str(folder / "extension.so"))

    for name in GUESTS:
        exercise_guest(folder / f"{name}.wasm", library)
