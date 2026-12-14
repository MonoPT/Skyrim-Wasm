"""Single-owner simulator. Handles 1 through 256 index a frozen property snapshot."""

import hashlib
import json
from pathlib import Path

import wasmtime as wasm


CONTRACT = json.loads(Path(__file__).with_name("contract.json").read_text())
VALUES = tuple(range(1, 257))
GUESTS = ("wat", "rust", "cpp", "assemblyscript")


def read(handle):
    if not 1 <= handle <= len(VALUES):
        return -1

    return VALUES[handle - 1]


def sum_range(first, count):
    if count < 0 or first < 1 or first + count > len(VALUES) + 1:
        return -1

    return sum(VALUES[first - 1:first - 1 + count])


def matches(signature, arity, results):
    if not isinstance(signature, wasm.FuncType):
        return False

    parameters = [str(value) for value in signature.params]
    returns = [str(value) for value in signature.results]

    return parameters == ["i32"] * arity and returns == results


def validate(module, grants):
    imports = CONTRACT["imports"]
    seen = set()

    for item in module.imports:
        if item.module != CONTRACT["namespace"] or item.name not in imports:
            raise ValueError("unrecognized import")

        if item.name not in grants or item.name in seen:
            raise ValueError("missing grant or duplicate import")

        if not matches(item.type, len(imports[item.name]), ["i32"]):
            raise ValueError("wrong import signature")

        seen.add(item.name)

    if seen != set(imports):
        raise ValueError("incomplete probe contract")

    exports = {item.name: item.type for item in module.exports}

    for name, arity in CONTRACT["exports"].items():
        returns = [] if name == "fault" else ["i32"]

        if not matches(exports.get(name), arity, returns):
            raise ValueError(f"wrong export {name}")


class Host:
    def __init__(self, path, generation=1):
        binary = path.read_bytes()
        self.digest = hashlib.sha256(binary).hexdigest()
        self.generation = generation
        self.pending = {}
        self.sequence = 0

        config = wasm.Config()
        config.consume_fuel = True

        engine = wasm.Engine(config)
        module = wasm.Module(engine, binary)
        validate(module, set(CONTRACT["imports"]))

        self.store = wasm.Store(engine)
        self.store.set_limits(memory_size=4 * 1024 * 1024)
        self.store.set_fuel(1000000)

        operations = {
            "read": read,
            "sum_range": sum_range,
            "defer": self.defer,
            "subscribe": self.subscribe,
        }

        bindings = []

        for item in module.imports:
            operation = operations[item.name]
            bindings.append(wasm.Func(self.store, item.type, operation))

        instance = wasm.Instance(self.store, module, bindings)
        self.exports = instance.exports(self.store)

    def call(self, name, *arguments):
        self.store.set_fuel(1000000)

        return self.exports[name](self.store, *arguments)

    def enqueue(self, kind, key):
        if len(self.pending) >= 2:
            return -2

        self.sequence += 1
        self.pending[self.sequence] = (kind, key)

        return self.sequence

    def defer(self, handle):
        if read(handle) < 0:
            return -1

        return self.enqueue("read", handle)

    def subscribe(self, event):
        if event != 7:
            return -1

        return self.enqueue("event", event)

    def deliver(self, generation, ticket, kind, key, saved):
        if generation != self.generation or self.pending.get(ticket) != (kind, key):
            return None

        del self.pending[ticket]
        value = read(key) if kind == "read" else 2

        return self.call("resume", saved, value)


def restore(module, record):
    if record["stage"] != "waiting" or record["schema"] != 1:
        raise ValueError("unsupported stage or schema")

    if hashlib.sha256(module.read_bytes()).hexdigest() != record["digest"]:
        raise ValueError("guest changed")

    host = Host(module, generation=record["generation"] + 1)
    handle = record["handle"]
    ticket = host.call("begin", handle)

    if ticket <= 0:
        raise ValueError("request rejected")

    result = host.deliver(host.generation, ticket, "read", handle, record["saved"])

    return result
