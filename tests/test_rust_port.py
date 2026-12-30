"""Run synthetic Skyrim PEX through the Rust converter and Wasmtime."""

from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import wasmtime


def words(*values):
    return struct.pack(f">{len(values)}H", *values)


def integer(value):
    return struct.pack(">Bi", 3, value)


def floating(value):
    return struct.pack(">Bf", 4, value)


def local(index):
    return bytes([1]) + words(index)


def script(*instructions, parameter=3, result=3, accumulator=3, extra_params=()):
    names = [
        b"Probe",
        b"",
        b"Run",
        b"Int",
        b"input",
        b"acc",
        b"i",
        b"cond",
        b"Bool",
        b"Float",
        b"scale",
        b"enabled",
    ]
    header = bytes.fromhex("fa57c0de03020001") + bytes(14) + words(len(names))
    strings = b"".join(words(len(name)) + name for name in names)
    # One object, unnamed state, one global function.
    obj = words(1, 1, 0, 0, 1, 0, 0, 1, 1, 1, 2, result, 1, 0, 0) + bytes([1])
    obj += words(1 + len(extra_params), 4, parameter)
    for index, kind in enumerate(extra_params, start=10):
        obj += words(index, kind)
    obj += words(3, 5, accumulator, 6, 3, 7, 8, len(instructions))
    obj += b"".join(instructions)
    return (
        header
        + strings
        + bytes([0])
        + words(0, 1, 0)
        + struct.pack(">I", len(obj) + 4)
        + obj
    )


def compile_pex(data):
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "Probe.pex"
        path.write_bytes(data)
        return subprocess.check_output(
            [
                "cargo",
                "run",
                "--locked",
                "-q",
                "-p",
                "papyrus-pex",
                "--example",
                "compile_scalar",
                "--",
                str(path),
            ],
            timeout=120,
        )


def execute(data, inputs):
    config = wasmtime.Config()
    config.consume_fuel = True
    engine = wasmtime.Engine(config)
    store = wasmtime.Store(engine)
    store.set_fuel(500000)
    module = wasmtime.Module(engine, compile_pex(data))
    run = wasmtime.Instance(store, module, []).exports(store)["run"]
    arguments = [value if isinstance(value, tuple) else (value,) for value in inputs]
    return [run(store, *args) for args in arguments]


class RustPortTests(unittest.TestCase):
    def test_sum_loop(self):
        n, acc, i, cond = map(local, range(4, 8))
        data = script(
            bytes([13]) + acc + integer(0),
            bytes([13]) + i + integer(0),
            bytes([16]) + cond + i + n,
            bytes([22]) + cond + integer(4),
            bytes([1]) + acc + acc + i,
            bytes([1]) + i + i + integer(1),
            bytes([20]) + integer(-4),
            bytes([26]) + acc,
        )
        self.assertEqual(execute(data, [-1, 0, 10, 100]), [0, 0, 45, 4950])

    def test_division_guards(self):
        divisor, acc = local(4), local(5)
        minimum = -(2**31)
        for opcode, expected in [(7, [37, minimum, -715827882]), (9, [37, 0, -2])]:
            with self.subTest(opcode=opcode):
                data = script(
                    bytes([13]) + acc + integer(37),
                    bytes([opcode]) + acc + integer(minimum) + divisor,
                    bytes([26]) + acc,
                )
                self.assertEqual(execute(data, [0, -1, 3]), expected)

    def test_taken_branch_and_early_return(self):
        n, acc = local(4), local(5)
        data = script(
            bytes([21]) + n + integer(2),
            bytes([26]) + integer(99),
            bytes([11]) + acc + n,
            bytes([26]) + acc,
        )
        self.assertEqual(execute(data, [0, 12, -(2**31)]), [99, -12, -(2**31)])

    def test_signed_comparisons(self):
        n, cond = local(4), local(7)
        for opcode, expected in [
            (15, [0, 1, 0]),
            (16, [1, 0, 0]),
            (17, [1, 1, 0]),
            (18, [0, 0, 1]),
            (19, [0, 1, 1]),
        ]:
            with self.subTest(opcode=opcode):
                data = script(
                    bytes([0]),
                    bytes([opcode]) + cond + n + integer(0),
                    bytes([22]) + cond + integer(2),
                    bytes([26]) + integer(1),
                    bytes([26]) + integer(0),
                )
                self.assertEqual(execute(data, [-1, 0, 1]), expected)

    def test_wrapping_arithmetic(self):
        n, acc = local(4), local(5)
        for opcode, expected in [(1, -(2**31)), (3, 2**31 - 2), (5, -2)]:
            literal = 2 if opcode == 5 else 1
            with self.subTest(opcode=opcode):
                data = script(
                    bytes([opcode]) + acc + n + integer(literal),
                    bytes([26]) + acc,
                )
                self.assertEqual(execute(data, [2**31 - 1]), [expected])

    def test_float_arithmetic_and_division_guard(self):
        n, acc = local(4), local(5)
        data = script(
            bytes([13]) + acc + floating(99.0),
            bytes([8]) + acc + floating(1.0) + n,
            bytes([2]) + acc + acc + floating(3.0),
            bytes([4]) + acc + acc + floating(1.0),
            bytes([6]) + acc + acc + floating(2.0),
            bytes([12]) + acc + acc,
            bytes([26]) + acc,
            parameter=9,
            result=9,
            accumulator=9,
        )
        inputs = [2.0, -0.0, 0.00001, float("nan"), 0.0001, -0.0001]
        self.assertEqual(execute(data, inputs), [-5, -202, -202, -202, -20004, 19996])

    def test_float_tolerance(self):
        n, cond = local(4), local(7)
        for opcode, expected in [
            (15, [0, 1, 1, 1, 0, 0]),
            (16, [1, 0, 0, 0, 0, 0]),
            (17, [1, 1, 1, 1, 0, 0]),
            (18, [0, 0, 0, 0, 1, 0]),
            (19, [0, 1, 1, 1, 1, 0]),
        ]:
            with self.subTest(opcode=opcode):
                data = script(
                    bytes([opcode]) + cond + n + floating(0),
                    bytes([26]) + cond,
                    parameter=9,
                    result=8,
                )
                inputs = [-0.001, -0.0001, 0.0, 0.0001, 0.001, float("nan")]
                self.assertEqual(execute(data, inputs), expected)

    def test_float_cast_and_truthiness(self):
        n, acc, cond = local(4), local(5), local(7)
        trunc = script(bytes([14]) + acc + n, bytes([26]) + acc, parameter=9)
        self.assertEqual(
            execute(trunc, [3.9, -3.9, float("nan"), float("inf"), -float("inf")]),
            [3, -3, 0, 2**31 - 1, -(2**31)],
        )
        negated = script(
            bytes([10]) + cond + n, bytes([26]) + cond, parameter=9, result=8
        )
        self.assertEqual(execute(negated, [-0.0, 0.1, float("nan")]), [1, 0, 0])

        branch = script(
            bytes([22]) + n + integer(2),
            bytes([26]) + floating(1),
            bytes([26]) + floating(0),
            parameter=9,
            result=9,
        )
        self.assertEqual(execute(branch, [-0.0, 0.1, float("nan")]), [0, 1, 1])

    def test_mixed_signature_and_int_to_float_cast(self):
        value, acc, scale, enabled = local(4), local(5), local(10), local(11)
        data = script(
            bytes([22]) + enabled + integer(3),
            bytes([14]) + acc + scale,
            bytes([6]) + acc + value + acc,
            bytes([26]) + acc,
            parameter=9,
            result=9,
            accumulator=9,
            extra_params=(3, 8),
        )
        inputs = [(1.25, -2, 1), (10.0, 3, 0), (0.25, 4, 1)]
        self.assertEqual(execute(data, inputs), [-2.5, 0.0, 1.0])
