"""A two-stage guest with explicit persistence and a simulated game clock."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import wasmtime as wasm

GUEST = """(module
    (func (export "begin") (param i32) (result i32)
        local.get 0
        i32.const 2
        i32.mul)
    (func (export "resume") (param i32 i32) (result i32)
        local.get 0
        local.get 1
        i32.add))
"""
MODULE_ID = hashlib.sha256(wasm.wat2wasm(GUEST)).hexdigest()


def instantiate():
    engine = wasm.Engine()
    store = wasm.Store(engine)
    instance = wasm.Instance(store, wasm.Module(engine, GUEST), [])
    return store, instance.exports(store)


def snapshot(path, state):
    if state["stage"] not in ("waiting", "applied"):
        raise ValueError("unresolved mutation")
    payload = json.dumps(state, sort_keys=True).encode()
    temporary = path.with_suffix(".tmp")
    temporary.write_bytes(hashlib.sha256(payload).digest() + payload)
    temporary.replace(path)


def load(path, handles):
    if path.stat().st_size > 4096:
        raise ValueError("size")
    data = path.read_bytes()
    if data[:32] != hashlib.sha256(data[32:]).digest():
        raise ValueError("checksum")
    state = json.loads(data[32:])
    if state["version"] != 1 or state["module"] != MODULE_ID:
        raise ValueError("version or module")
    if state["handle"] not in handles:
        raise ValueError("unresolved handle")
    if state["stage"] not in ("waiting", "applied"):
        raise ValueError("stage")
    if state["remaining"] < 0:
        raise ValueError("timer")
    return state


def start(path):
    store, exports = instantiate()
    snapshot(path, {
        "version": 1,
        "module": MODULE_ID,
        "stage": "waiting",
        "request": 37,
        "handle": "fixture:1",
        "local": exports["begin"](store, 20),
        "remaining": 5,
        "effects": [],
    })


def restore(source, destination):
    handles = {"fixture:1": 2}
    state = load(source, handles)
    store, exports = instantiate()
    generation = 9
    applied = 0
    for epoch, request, tick in [(8, 37, 5), (9, 38, 5), (9, 37, 4), (9, 37, 5), (9, 37, 6)]:
        if epoch != generation or request != state["request"]:
            continue
        if state["stage"] != "waiting" or tick < state["remaining"]:
            continue
        result = exports["resume"](store, state["local"], handles[state["handle"]])
        state["effects"].append(result)
        state["stage"] = "applied"
        applied += 1
    assert state["effects"] == [42]
    snapshot(destination, state)
    print(applied)


def reject(operation):
    try:
        operation()
    except ValueError:
        return
    raise AssertionError("invalid state accepted")


def test():
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        pending = root / "pending"
        done = root / "done"
        copy = root / "copy"
        command = [sys.executable, __file__]
        subprocess.run(command + ["start", pending], check=True)
        for source, target, expected in [(pending, done, 1), (done, copy, 0), (pending, copy, 1)]:
            actual = subprocess.check_output(command + ["restore", source, target])
            assert int(actual) == expected
        handles = {"fixture:1": 2}
        state = load(pending, handles)
        reject(lambda: load(pending, {}))
        reject(lambda: snapshot(copy, dict(state, stage="uncertain")))
        for change in ({"version": 2}, {"module": "changed"}, {"remaining": -1}):
            snapshot(copy, dict(state, **change))
            reject(lambda: load(copy, handles))
        for data in (pending.read_bytes()[:-1], bytes(4097)):
            copy.write_bytes(data)
            reject(lambda: load(copy, handles))
        print("Three restores passed. Seven invalid cases rejected.")


if __name__ == "__main__":
    if len(sys.argv) == 1:
        test()
    elif sys.argv[1] == "start":
        start(Path(sys.argv[2]))
    else:
        restore(Path(sys.argv[2]), Path(sys.argv[3]))
