"""Cache portable WASM bytes in a private, trusted experiment directory."""

from dataclasses import asdict, replace
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import wasmtime as wasm

from compiler import check_policy, lower
from pex import Reader, fixture
from policies import key_for


def load_or_compile(folder, data, revision):
    owner, functions = Reader(data).read()
    function = next(item for item in functions if item.name == "Sum")
    check_policy(function, {"sum"}, set())

    key = replace(key_for(data, owner, function), compiler=revision)
    encoded = json.dumps(asdict(key), sort_keys=True).encode()
    file = folder / sha256(encoded).hexdigest()

    config = wasm.Config()
    config.consume_fuel = True
    engine = wasm.Engine(config)

    if file.exists():
        record = file.read_bytes()
        binary = record[32:]

        if sha256(encoded + binary).digest() != record[:32]:
            raise ValueError("artifact checksum mismatch")

        source = "hit"
    else:
        binary = lower(function)
        source = "miss"

    module = wasm.Module(engine, binary)
    store = wasm.Store(engine)
    store.set_fuel(10000)

    run = wasm.Instance(store, module, []).exports(store)["run"]
    assert run(store, 10) == 45

    if source == "miss":
        temporary = file.with_suffix(".tmp")
        temporary.write_bytes(sha256(encoded + binary).digest() + binary)
        temporary.replace(file)

    return source


def experiment():
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        data = fixture()

        assert load_or_compile(folder, data, "v1") == "miss"

        command = [sys.executable, "-B", __file__, name]
        assert subprocess.check_output(command).strip() == b"hit"

        first = next(folder.iterdir())
        assert load_or_compile(folder, data, "v2") == "miss"

        first.write_bytes(first.read_bytes()[:-1])

        try:
            load_or_compile(folder, data, "v1")
        except ValueError as error:
            assert str(error) == "artifact checksum mismatch"
        else:
            raise AssertionError("corrupt artifact accepted")

        print("Disk cache miss, fresh process hit, version change and corruption checks passed.")


if __name__ == "__main__":
    if len(sys.argv) == 1:
        experiment()
    else:
        print(load_or_compile(Path(sys.argv[1]), fixture(), "v1"))
