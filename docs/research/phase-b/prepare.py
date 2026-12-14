"""Export the checked loop for two native execution paths."""

from pathlib import Path
import sys
from time import perf_counter_ns

import wasmtime as wasm

from compiler import lower
from pex import Reader, fixture


def export_rows(function):
    names = [name for name, kind in function.parameters + function.locals]

    if len(names) != 5:
        raise ValueError("benchmark expects five slots")

    rows = []

    for op, *args in function.code:
        operands = []

        for arg in args:
            if isinstance(arg, int):
                operands.append(f"0 {arg}")
            else:
                operands.append(f"1 {names.index(arg)}")

        rows.append(" ".join([op, *operands]))

    return "\n".join(rows) + "\n"


def main(folder):
    data = fixture()
    config = wasm.Config()
    config.consume_fuel = True
    engine = wasm.Engine(config)

    print("sample,decode_ns,lower_ns,compile_ns,instantiate_ns")

    for sample in range(11):
        start = perf_counter_ns()
        owner, functions = Reader(data).read()
        function = next(item for item in functions if item.name == "Sum")
        decoded = perf_counter_ns()

        binary = lower(function)
        lowered = perf_counter_ns()

        module = wasm.Module(engine, binary)
        compiled = perf_counter_ns()

        store = wasm.Store(engine)
        instance = wasm.Instance(store, module, [])
        ready = perf_counter_ns()

        store.set_fuel(100000)
        assert instance.exports(store)["run"](store, 10) == 45

        times = [decoded - start, lowered - decoded, compiled - lowered, ready - compiled]
        print(sample, *times, sep=",")

    (folder / "sum.wasm").write_bytes(binary)
    (folder / "sum.txt").write_text(export_rows(function))


if __name__ == "__main__":
    main(Path(sys.argv[1]))
