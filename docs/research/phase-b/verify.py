"""Run without Python optimization. All fixtures are local and self-authored."""

from dataclasses import replace
from pathlib import Path
import random
import sys

import wasmtime as wasm

from compiler import Ineligible, lower
from pex import Reader, fixture
from policies import ModuleCache, Registry, key_for
from reference import interpret


def rejects(operation):
    try:
        operation()
    except ValueError:
        return

    raise AssertionError("unexpected acceptance")


def verify_lifetime():
    host = Registry()
    handle = 2**40 + 7
    host.live[handle] = "actor"

    first = host.retain(handle, "actor")
    alias = host.retain(handle, "actor")

    assert host.events == [("retain", handle)]
    assert host.resolve(first, "actor") == host.resolve(alias, "actor")

    host.release(first)
    rejects(lambda: host.release(first))
    rejects(lambda: host.resolve(first, "actor"))
    rejects(lambda: host.resolve(alias, "location"))

    assert host.resolve(alias, "actor") == handle

    del host.live[handle]
    rejects(lambda: host.resolve(alias, "actor"))

    host.release(alias)
    assert host.events[-1] == ("release", handle)

    host.live[handle] = "actor"
    old = host.retain(handle, "actor")
    host.reset()

    host.live[handle] = "actor"
    current = host.retain(handle, "actor")

    assert current.number == first.number
    rejects(lambda: host.resolve(old, "actor"))
    rejects(lambda: host.resolve(first, "actor"))
    assert host.resolve(current, "actor") == handle

    host.release(current)
    assert host.events == [("retain", handle), ("release", handle)] * 3


def verify_cache(cache, owner, function, data):
    allowed = {"sum"}
    arguments = (owner, function, data, allowed)
    original = cache.prepare(*arguments, set())

    assert cache.prepare(*arguments, set()) is original

    rejects(lambda: cache.prepare(*arguments, {"sum"}))
    rejects(lambda: cache.prepare(*arguments, set(), enabled=False))
    rejects(lambda: cache.prepare(owner, function, data, set(), set()))

    key = key_for(data, owner, function)
    overrides = {
        "content": "changed",
        "identity": ("Other",),
        "compiler": "next",
        "runtime": "next",
        "target": "other",
        "configuration": "other",
        "abi": 2,
        "semantics": "updated",
    }

    for field, value in overrides.items():
        changed = replace(key, **{field: value})
        assert changed not in cache.entries

    # Change only the compilation timestamp, keeping the decoded program identical.
    edited = bytearray(data)
    edited[15] ^= 1

    assert Reader(edited).read() == Reader(data).read()
    assert cache.prepare(owner, function, edited, allowed, set()) is not original


def compare(engine, function, module, cases, expected):
    store = wasm.Store(engine)
    instance = wasm.Instance(store, module, [])
    run = instance.exports(store)["run"]

    for argument in cases:
        store.set_fuel(3000000)

        actual = run(store, argument)
        reference = interpret(function, argument)

        assert actual == reference == expected(argument), (function.name, argument)

    print(function.name, len(cases), "matches")


def verify_negation(engine, compiled_path):
    fixture_path = Path(__file__).with_name("Negate.hex")
    owner, functions = Reader(bytes.fromhex(fixture_path.read_text())).read()

    if compiled_path is not None:
        assert Reader(compiled_path.read_bytes()).read() == (owner, functions)

    assert owner == "Negate"
    (function,) = (entry for entry in functions if entry.name == "NegateInt")
    (negation, return_) = function.code
    assert negation == ("neg", return_[1], "value")
    assert return_[0] == "return"

    minimum = -(2**31)
    maximum = 2**31 - 1
    module = wasm.Module(engine, lower(function))
    cases = [minimum, minimum + 1, -7, -1, 0, 1, 7, maximum]
    compare(engine, function, module, cases, lambda x: minimum if x == minimum else -x)

    destination = negation[1]
    rejects(
        lambda: lower(
            replace(function, code=(("neg", destination, destination), return_))
        )
    )
    rejects(lambda: lower(replace(function, locals=((destination, "Bool"),))))
    rejects(lambda: lower(replace(function, code=(("neg", "field", "value"), return_))))


def verify_integer_comparisons(engine, compiled_path):
    fixture_path = Path(__file__).with_name("CompareInt.hex")
    owner, functions = Reader(bytes.fromhex(fixture_path.read_text())).read()

    if compiled_path is not None:
        assert Reader(compiled_path.read_bytes()).read() == (owner, functions)

    minimum = -(2**31)
    maximum = 2**31 - 1
    cases = [minimum, minimum + 1, -1, 0, 1, 2, maximum]
    expected = {
        "LessOrEqual": ("le", {minimum + 1, -1, 0, 1}),
        "Greater": ("gt", {minimum, 2, maximum}),
        "GreaterOrEqual": ("ge", {minimum, 1, 2, maximum}),
    }

    assert owner == "CompareInt"
    assert {function.name for function in functions if function.flags == 1} == set(
        expected
    )

    for function in functions:
        if function.name in expected:
            operation, matches = expected[function.name]
            assert any(row[0] == operation for row in function.code)
            module = wasm.Module(engine, lower(function))
            compare(engine, function, module, cases, lambda x: int(x in matches))


def main():
    data = fixture()
    owner, functions = Reader(data).read()

    if len(sys.argv) > 1:
        original = Path(sys.argv[1]).read_bytes()
        assert Reader(original).read() == (owner, functions)

    for length in range(len(data)):
        rejects(lambda: Reader(data[:length]).read())

    rejects(lambda: Reader(data + b"x").read())
    rejects(lambda: Reader(b"!" + data[1:]).read())

    config = wasm.Config()
    config.consume_fuel = True
    engine = wasm.Engine(config)
    verify_negation(engine, Path(sys.argv[2]) if len(sys.argv) > 2 else None)
    verify_integer_comparisons(engine, Path(sys.argv[3]) if len(sys.argv) > 3 else None)
    cache = ModuleCache(engine)
    allowed = {function.name.casefold() for function in functions}
    eligible = {}

    for function in functions:
        try:
            module = cache.prepare(owner, function, data, allowed, set())
        except Ineligible as reason:
            print(function.name, reason)
            continue

        eligible[function.name] = (function, module)

    assert set(eligible) == {"Sum", "Affine"}
    assert len(cache.entries) == 2

    randomizer = random.Random(42)
    limits = list(range(-64, 257)) + [1000, 10000, 65536]
    arguments = [randomizer.randint(-1000000, 1000000) for _ in range(2000)]

    compare(engine, *eligible["Sum"], limits, lambda n: max(0, n) * (n - 1) // 2)
    compare(engine, *eligible["Affine"], arguments, lambda x: 3 * x - 7)

    function, module = eligible["Sum"]
    verify_cache(cache, owner, function, data)

    for index, replacement in [
        (8, ("jump", -100)),
        (3, ("unless", "::temp0", 25)),
        (0, ("assign", "field", 1)),
        (0, ("assign", "total", "field")),
        (0, ("assign", "total", "index")),
        (3, ("unless", "total", 6)),
        (9, ("return", "::temp1")),
        (9, ("return", "::temp0")),
    ]:
        code = list(function.code)
        code[index] = replacement

        changed = replace(function, code=tuple(code))
        rejects(lambda: lower(changed))

    store = wasm.Store(engine)
    run = wasm.Instance(store, module, []).exports(store)["run"]
    store.set_fuel(100)

    try:
        run(store, 10000)
    except wasm.Trap as trap:
        assert trap.trap_code == wasm.TrapCode.OUT_OF_FUEL
    else:
        raise AssertionError("missing fuel trap")

    verify_lifetime()
    print("Decoder, selection, cache, budget and handle checks passed.")


if __name__ == "__main__":
    main()
