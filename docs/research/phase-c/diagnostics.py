import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys

import wasmtime

from host import GUESTS, Host


def unsigned(stream):
    value = 0

    for shift in range(0, 35, 7):
        byte = stream.read(1)[0]
        value |= (byte & 127) << shift

        if byte < 128:
            return value

    raise ValueError("invalid section length")


def code_start(path):
    # Only examine modules already validated by Wasmtime.
    with path.open("rb") as stream:
        stream.seek(8)

        while section := stream.read(1):
            size = unsigned(stream)

            if section == b"\x0a":
                return stream.tell()

            stream.seek(size, 1)

    raise ValueError("missing code section")


def locate(path, digest, offset):
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        return None

    address = offset - code_start(path)
    tool = Path(os.environ["WASI_SDK_PATH"]) / "bin/llvm-dwarfdump"

    output = subprocess.check_output([tool, f"--lookup={address:#x}", path], text=True)
    match = re.search(r"Line info: file '([^']+)', line (\d+)", output)

    if not match:
        return None

    return Path(match[1]).name, int(match[2])


folder = Path(sys.argv[1])

for guest in (*GUESTS, "debug"):
    path = folder / f"{guest}.wasm"
    host = Host(path)

    try:
        host.call("fault")
    except wasmtime.Trap as trap:
        frame = trap.frames[0]

        print(guest, host.digest, trap.trap_code, frame.func_index, frame.module_offset)

        if guest == "debug":
            assert locate(path, "mismatched", frame.module_offset) is None

            filename, line = locate(path, host.digest, frame.module_offset)
            source = (folder / filename).read_text().splitlines()

            assert source[line - 1].strip() == "__builtin_trap();"
            print(filename, line)
    else:
        raise AssertionError("expected a trap")
