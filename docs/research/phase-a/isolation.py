"""Resource policies for self-authored Wasmtime fixtures."""
from threading import Timer

import wasmtime as wasm


def expect_error(operation):
    try:
        operation()
    except wasm.WasmtimeError:
        return
    raise AssertionError("policy unexpectedly allowed operation")


def expect_trap(operation, expected):
    try:
        operation()
    except wasm.Trap as trap:
        assert trap.trap_code == expected
        return
    raise AssertionError("expected trap")


def exercise():
    config = wasm.Config()
    config.consume_fuel = True
    engine = wasm.Engine(config)
    guest = wasm.Module(engine, """(module
        (memory (export "memory") 1)
        (table (export "table") 1 funcref)
        (func (export "run") (result i32) i32.const 42)
        (func (export "stop") unreachable)
        (func (export "divide") (param i32) (result i32)
            i32.const 42 local.get 0 i32.div_s)
        (func (export "grow") (result i32) i32.const 1 memory.grow)
        (func (export "spin") (loop br 0)))""")

    def create():
        store = wasm.Store(engine)
        store.set_limits(memory_size=131072, table_elements=2, instances=1, tables=1, memories=1)
        store.set_fuel(10000)
        instance = wasm.Instance(store, guest, [])
        return store, instance.exports(store)

    owner, first = create()
    peer, second = create()
    first["memory"].write(owner, b"X", 0)
    assert second["memory"].read(peer, 0, 1) == b"\0"
    assert first["grow"](owner) == 1
    assert first["grow"](owner) == -1
    assert first["memory"].size(owner) == 2
    assert first["table"].grow(owner, 1, None) == 1
    expect_error(lambda: first["table"].grow(owner, 1, None))
    expect_error(lambda: wasm.Instance(owner, guest, []))
    expect_trap(lambda: first["stop"](owner), wasm.TrapCode.UNREACHABLE)
    expect_trap(lambda: first["divide"](owner, 0), wasm.TrapCode.INTEGER_DIVISION_BY_ZERO)
    expect_trap(lambda: first["spin"](owner), wasm.TrapCode.OUT_OF_FUEL)
    assert second["run"](peer) == 42
    assert first["memory"].read(owner, 0, 1) == b"X"

    denied = wasm.Module(engine, '(module (import "demo" "unavailable" (func)))')
    linker = wasm.Linker(engine)
    expect_error(lambda: linker.instantiate(wasm.Store(engine), denied))
    oversized = wasm.Module(engine, "(module (memory 3))")
    limited = wasm.Store(engine)
    limited.set_limits(memory_size=131072)
    expect_error(lambda: wasm.Instance(limited, oversized, []))


def recursion():
    engine = wasm.Engine()
    store = wasm.Store(engine)
    module = wasm.Module(engine, """(module
        (func $recurse (export "recurse") call $recurse))""")
    recurse = wasm.Instance(store, module, []).exports(store)["recurse"]
    expect_trap(lambda: recurse(store), wasm.TrapCode.STACK_OVERFLOW)


def interrupt():
    config = wasm.Config()
    config.epoch_interruption = True
    engine = wasm.Engine(config)
    store = wasm.Store(engine)
    store.set_epoch_deadline(1)
    module = wasm.Module(engine, '(module (func (export "spin") (loop br 0)))')
    spin = wasm.Instance(store, module, []).exports(store)["spin"]
    timer = Timer(0.02, engine.increment_epoch)
    timer.start()
    expect_trap(lambda: spin(store), wasm.TrapCode.INTERRUPT)
    timer.join()


if __name__ == "__main__":
    exercise()
    recursion()
    interrupt()
    print("Resource, trap, store separation and epoch checks passed.")
