"""Run synthetic Skyrim PEX through the Rust converter and Wasmtime."""

from pathlib import Path
import runpy
import struct
from types import SimpleNamespace
import subprocess
import tempfile
import unittest

import wasmtime

from tools.check_rust_probe import CASES


def words(*values):
    return struct.pack(f">{len(values)}H", *values)


def integer(value):
    return struct.pack(">Bi", 3, value)


def floating(value):
    return struct.pack(">Bf", 4, value)


def local(index):
    return bytes([1]) + words(index)


def script(
    *instructions,
    parameter=3,
    result=3,
    accumulator=3,
    extra_params=(),
    parent=None,
    member=b"GetStage",
):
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
        parent or b"",
        member,
        b"self",
        b"String",
        b"hi:",
        b"Int[]",
        b"Float[]",
        b"Bool[]",
        b"String[]",
        b"Actor",
        b"Actor[]",
        b"GetState",
    ]
    header = bytes.fromhex("fa57c0de03020001") + bytes(14) + words(len(names))
    strings = b"".join(words(len(name)) + name for name in names)
    # One object and one function in the unnamed state.
    obj = words(12, 1, 0, 0, 1, 0, 0, 1, 1, 1, 2, result, 1, 0, 0) + bytes(
        [int(parent is None)]
    )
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


def compile_pex(data, *options):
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
                *options,
            ],
            stderr=subprocess.PIPE,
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
    def test_deferred_probe_arithmetic_offline(self):
        # Synthetic equivalent of RustPortProbe.Run. No game logs are produced.
        data = script(
            bytes([1]) + local(5) + local(4) + integer(7),
            bytes([26]) + local(5),
        )
        self.assertEqual(
            execute(data, [value for value, _ in CASES]),
            [expected for _, expected in CASES],
        )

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
        inputs = [-1, 0, 10, 100]
        outputs = execute(data, inputs)
        self.assertEqual(outputs, [0, 0, 45, 4950])
        # Feed the same instructions to the repository's Phase B interpreter.
        interpret = runpy.run_path("docs/research/phase-b/reference.py")["interpret"]
        function = SimpleNamespace(
            parameters=[("n", "Int")],
            code=[
                ("assign", "acc", 0),
                ("assign", "i", 0),
                ("lt", "cond", "i", "n"),
                ("unless", "cond", 4),
                ("add", "acc", "acc", "i"),
                ("add", "i", "i", 1),
                ("jump", -4),
                ("return", "acc"),
            ],
        )
        self.assertEqual(outputs, [interpret(function, value) for value in inputs])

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
        # OpenPapyrus Variable::IsTruthyValue() (Variable.cpp:236) uses |v| >= 0.0001f,
        # so tiny floats and NaN are falsy.
        negated = script(
            bytes([10]) + cond + n, bytes([26]) + cond, parameter=9, result=8
        )
        self.assertEqual(
            execute(negated, [-0.0, 0.00001, 0.0001, 0.1, float("nan")]),
            [1, 1, 0, 0, 1],
        )

        branch = script(
            bytes([22]) + n + integer(2),
            bytes([26]) + floating(1),
            bytes([26]) + floating(0),
            parameter=9,
            result=9,
        )
        self.assertEqual(
            execute(branch, [-0.0, 0.00001, 0.0001, 0.1, float("nan")]),
            [0, 0, 1, 1, 0],
        )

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


def host_module(data):
    engine = wasmtime.Engine()
    return wasmtime.Store(engine), wasmtime.Module(engine, compile_pex(data))


def bind(store, module, callbacks):
    functions = [
        wasmtime.Func(store, item.type, callbacks[item.name]) for item in module.imports
    ]
    return wasmtime.Instance(store, module, functions).exports(store)["run"]


class HostReads(unittest.TestCase):
    def test_stage_calls_resolve_self_each_time(self):
        call = bytes([23]) + local(13) + local(14) + local(7) + integer(1) + local(4)
        data = script(
            call,
            call,
            bytes([26]) + local(7),
            result=8,
            parent=b"Quest",
            member=b"IsStageDone",
        )
        store, module = host_module(data)
        self.assertEqual(
            [(i.module, i.name) for i in module.imports],
            [("env", "host_self_form_id"), ("env", "host_is_quest_stage_done")],
        )
        events = []

        def stage(form, index):
            events.append((form, index))
            return int(index == 20)

        run = bind(
            store,
            module,
            {"host_self_form_id": lambda: 42, "host_is_quest_stage_done": stage},
        )
        self.assertEqual(run(store, 20), 1)
        self.assertEqual(events, [(42, 20), (42, 20)])
        with self.assertRaises(wasmtime.WasmtimeError):
            wasmtime.Instance(store, module, [])

    def test_read_only_methods(self):
        for parent, member, callback, kind, value in [
            (b"Quest", b"GetCurrentStageID", "host_get_quest_stage", 3, 10),
            (b"Quest", b"IsCompleted", "host_is_quest_completed", 8, 1),
            (b"GlobalVariable", b"GetValue", "host_read_global_f32", 9, 3.25),
            (b"Actor", b"GetPositionZ", "host_get_ref_pos_z", 9, -18.5),
        ]:
            with self.subTest(member=member):
                call = bytes([23]) + local(13) + local(14) + local(5) + integer(0)
                data = script(
                    call,
                    bytes([26]) + local(5),
                    parent=parent,
                    member=member,
                    result=kind,
                    accumulator=kind,
                )
                store, module = host_module(data)
                run = bind(
                    store,
                    module,
                    {
                        "host_self_form_id": lambda: 99,
                        callback: lambda form: value if form == 99 else 0,
                    },
                )
                self.assertEqual(run(store, 1), value)

    def test_properties_use_active_instance_and_lowercase_hash(self):
        expected = 2166136261
        for byte in b"myintprop":
            expected = ((expected ^ byte) * 16777619) & 0xFFFFFFFF

        for kind, callback, value in [
            (3, "host_prop_get_i32", 5),
            (8, "host_prop_get_i32", 1),
            (9, "host_prop_get_f32", 2.5),
            (15, "host_prop_get_str", 0),
        ]:
            with self.subTest(kind=kind):
                get = bytes([28]) + local(13) + local(14) + local(5)
                data = script(
                    get,
                    bytes([26]) + local(5),
                    parent=b"Quest",
                    member=b"MyIntProp",
                    result=kind,
                    accumulator=kind,
                )
                store, module = host_module(data)
                reads = []

                def read(form, prop):
                    reads.append((form, prop & 0xFFFFFFFF))
                    return value

                run = bind(store, module, {callback: read})
                self.assertEqual(run(store, 1), value)
                self.assertEqual(reads, [(0, expected)])

    def test_rejects_unbound_or_unsupported_calls(self):
        for parent, method, receiver, count in [
            (None, b"GetStage", 14, 0),
            (b"Actor", b"GetStage", 14, 0),
            (b"Quest", b"Start", 14, 0),
            (b"Quest", b"GetStage", 4, 0),
            (b"Quest", b"GetStage", 14, 1),
        ]:
            call = (
                bytes([23])
                + local(13)
                + local(receiver)
                + local(5)
                + integer(count)
                + integer(0) * count
            )
            data = script(call, bytes([26]) + local(5), parent=parent, member=method)
            with (
                self.subTest(method=method),
                self.assertRaises(subprocess.CalledProcessError) as error,
            ):
                compile_pex(data)
            self.assertIn(b"Unsupported", error.exception.stderr)


def literal(index):
    return bytes([2]) + words(index)


class GuestStrings(unittest.TestCase):
    def test_write_payloads(self):
        for value, tag, raw in [
            (integer(-42), 0, -42),
            (floating(1.5), 1, 0x3FC00000),
            (bytes([5, 1]), 2, 1),
            (literal(16), 4, b"hi:"),
        ]:
            with self.subTest(tag=tag):
                data = script(
                    bytes([29]) + local(13) + local(14) + value,
                    bytes([26]) + local(4),
                    parent=b"Quest",
                    member=b"Label",
                )
                store, module = host_module(data)
                writes = []

                def write(caller, receiver, ptr, size, kind, payload, length):
                    memory = caller.get("memory")
                    name = bytes(memory.read(caller, ptr, ptr + size))
                    if kind == 4:
                        payload = bytes(memory.read(caller, payload, payload + length))
                    else:
                        self.assertEqual(length, 0)
                    writes.append((receiver, name, kind, payload))

                callback = wasmtime.Func(
                    store, module.imports[0].type, write, access_caller=True
                )
                run = wasmtime.Instance(store, module, [callback]).exports(store)["run"]
                self.assertEqual(run(store, 7), 7)
                self.assertEqual(writes, [(-1, b"Label", tag, raw)])

    def test_write_trap_propagates_once(self):
        data = script(
            bytes([29]) + local(13) + local(14) + local(4),
            bytes([26]) + local(4),
            parent=b"Quest",
        )
        store, module = host_module(data)
        attempts = []

        def write(*args):
            attempts.append(args)
            raise wasmtime.Trap("setter rejected")

        run = bind(store, module, {"host_prop_set": write})
        with self.assertRaises(wasmtime.Trap):
            run(store, 5)
        self.assertEqual(len(attempts), 1)

    def test_string_equality_uses_host(self):
        data = script(
            bytes([13]) + local(5) + literal(16),
            bytes([15]) + local(7) + local(5) + local(4),
            bytes([26]) + local(7),
            parameter=15,
            accumulator=15,
            result=8,
        )
        store, module = host_module(data)
        run = bind(store, module, {"host_str_eq": lambda a, b: int(a != b)})
        self.assertEqual(run(store, 0), 1)

    def test_string_and_none_casts_and_truthiness(self):
        # String -> Int cast uses host_str_to_i32.
        data = script(
            bytes([14]) + local(5) + literal(16),
            bytes([26]) + local(5),
        )
        store, module = host_module(data)
        run = bind(store, module, {"host_str_to_i32": lambda handle: handle & 0xFFFF})
        self.assertEqual(run(store, 0), 3)

        # Bool -> String cast uses host_bool_to_str.
        bool_str = script(
            bytes([14]) + local(5) + local(4),
            bytes([26]) + local(5),
            parameter=8,
            accumulator=15,
            result=15,
        )
        store, module = host_module(bool_str)
        run = bind(
            store, module, {"host_bool_to_str": lambda v: 0x1004 if v else 0x2005}
        )
        self.assertEqual(run(store, 1), 0x1004)
        self.assertEqual(run(store, 0), 0x2005)

        # None -> Bool via NOT produces 1 without any host callback.
        none_not = script(
            bytes([10]) + local(7) + bytes([0]),
            bytes([26]) + local(7),
            result=8,
        )
        self.assertEqual(execute(none_not, [0]), [1])

        # String truthiness via JMPF checks length bits (handle & 0xFFFF != 0).
        str_branch = script(
            bytes([22]) + local(4) + integer(2),
            bytes([26]) + integer(1),
            bytes([26]) + integer(0),
            parameter=15,
            result=3,
        )
        store, module = host_module(str_branch)
        run = bind(store, module, {})
        self.assertEqual(run(store, 0), 0)
        self.assertEqual(run(store, 0x04000003), 1)

    def test_object_cast_array_eq_and_reserved_members_from_pex(self):
        # Object -> Object CAST emits 3-arg target type name ("Actor") and calls host_obj_cast.
        cast_pex = script(
            bytes([14]) + local(5) + local(4),
            bytes([26]) + local(5),
            parameter=21,
            accumulator=21,
            result=21,
        )
        store, module = host_module(cast_pex)
        seen_types = []

        def obj_cast(caller, handle, ptr, size):
            mem = caller.get("memory")
            seen_types.append((handle, bytes(mem.read(caller, ptr, ptr + size))))
            return 99 if handle == 7 else 0

        fn = wasmtime.Func(store, module.imports[0].type, obj_cast, access_caller=True)
        run = wasmtime.Instance(store, module, [fn]).exports(store)["run"]
        self.assertEqual(run(store, 7), 99)
        self.assertEqual(run(store, 3), 0)
        self.assertEqual(seen_types, [(7, b"Actor"), (3, b"Actor")])

        # Array CMP_EQ emits host_array_eq and Array NOT emits host_array_length > 0.
        arr_pex = script(
            bytes([15]) + local(7) + local(4) + local(10),
            bytes([22]) + local(7) + integer(2),
            bytes([26]) + bytes([5, 1]),
            bytes([10]) + local(7) + local(4),
            bytes([26]) + local(7),
            parameter=17,
            extra_params=(17,),
            result=8,
        )
        store, module = host_module(arr_pex)
        run = bind(
            store,
            module,
            {
                "host_array_eq": lambda a, b: int(a == b),
                "host_array_length": lambda h: 0 if h <= 1 else 3,
            },
        )
        self.assertEqual(run(store, 5, 5), 1)
        self.assertEqual(run(store, 1, 2), 1)  # not equal -> NOT(empty array) == 1
        self.assertEqual(run(store, 2, 3), 0)  # not equal -> NOT(non-empty array) == 0

        # Reading `self` (mem 0) in PEX calls host_read_member_obj(0).
        self_pex = script(
            bytes([13]) + local(5) + local(14),
            bytes([26]) + local(5),
            accumulator=21,
            result=21,
            parent=b"Quest",
        )
        store, module = host_module(self_pex)
        run = bind(
            store, module, {"host_read_member_obj": lambda idx: 55 if idx == 0 else 0}
        )
        self.assertEqual(run(store, 0), 55)

    def test_rejects_bad_strings_and_receivers(self):
        write = bytes([29]) + local(13)
        for instruction, name, parent in [
            (write + local(14) + local(4), b"Label", None),
            (write + local(4) + local(4), b"Label", b"Quest"),
            (write + local(14) + local(4), b"", b"Quest"),
            (write + local(14) + local(4), b"x" * 4097, b"Quest"),
            (write + local(14) + literal(13), b"a\0b", b"Quest"),
            (bytes([27]) + local(5) + literal(16) + integer(1), b"", None),
        ]:
            with self.assertRaises(subprocess.CalledProcessError):
                compile_pex(
                    script(
                        instruction, bytes([26]) + local(4), parent=parent, member=name
                    )
                )
        # Casting Array -> Int is rejected per OpenPapyrus CodeTasklet::ConvertVariable.
        with self.assertRaises(subprocess.CalledProcessError):
            compile_pex(
                script(
                    bytes([14]) + local(5) + local(4),
                    bytes([26]) + local(5),
                    parameter=17,
                    accumulator=3,
                    result=3,
                )
            )


class PrimitiveArrays(unittest.TestCase):
    def test_numeric_callbacks(self):
        for array_type, scalar, raw_type, tag, value, bits, result in [
            (17, 3, 3, 0, integer(-3), -3, -3),
            (18, 9, 4, 1, floating(1.5), 0x3FC00000, 1.5),
            (19, 8, 5, 2, bytes([5, 1]), 1, 1),
        ]:
            with self.subTest(array_type=array_type):
                data = script(
                    bytes([30]) + local(4) + integer(3),
                    bytes([31]) + local(6) + local(4),
                    bytes([33]) + local(4) + integer(2) + value,
                    bytes([32]) + local(5) + local(4) + integer(2),
                    bytes([34]) + local(4) + local(6) + local(5) + integer(0),
                    bytes([35]) + local(4) + local(6) + value + integer(-1),
                    bytes([26]) + local(5),
                    parameter=array_type,
                    accumulator=scalar,
                    result=scalar,
                )
                store, module = host_module(data)
                events = []

                def record(name, returned):
                    def callback(*args):
                        events.append((name, args))
                        return returned

                    return callback

                run = bind(
                    store,
                    module,
                    {
                        "host_array_create": record("create", 41),
                        "host_array_length": record("length", 3),
                        "host_array_set_i32": record("set", 1),
                        "host_array_get_i32": record("get", bits),
                        "host_array_find": record("find", 2),
                    },
                )
                self.assertEqual(run(store, 0), result)
                self.assertEqual(
                    events,
                    [
                        ("create", (raw_type, 3)),
                        ("length", (41,)),
                        ("set", (41, 2, tag, bits)),
                        ("get", (41, 2, tag)),
                        ("find", (41, tag, bits, 0, 0)),
                        ("find", (41, tag, bits, -1, 1)),
                    ],
                )

    def test_string_search_spans(self):
        data = script(
            bytes([33]) + local(4) + integer(1) + literal(16),
            bytes([32]) + local(5) + local(4) + integer(1),
            bytes([35]) + local(4) + local(6) + local(5) + integer(-1),
            bytes([26]) + local(6),
            parameter=20,
            accumulator=15,
        )
        store, module = host_module(data)
        events = []

        def write(handle, index, offset, length):
            events.append((handle, index, offset, length))
            return 1

        def find(handle, offset, length, start, reverse):
            events.append((handle, offset, length, start, reverse))
            return -1

        run = bind(
            store,
            module,
            {
                "host_array_set_str": write,
                "host_array_get_str": lambda handle, index: -2147483645,
                "host_array_find_str": find,
            },
        )
        self.assertEqual(run(store, 42), -1)
        self.assertEqual(events, [(42, 1, 1028, 3), (42, 32768, 3, -1, 1)])

    def test_array_handle_return(self):
        data = script(
            bytes([30]) + local(5) + local(4),
            bytes([26]) + local(5),
            accumulator=17,
            result=17,
        )
        store, module = host_module(data)
        run = bind(store, module, {"host_array_create": lambda kind, length: 77})
        self.assertEqual(run(store, 2), 77)

    def test_rejects_mismatched_array_operations(self):
        for instruction in [
            bytes([30]) + local(5) + integer(1),
            bytes([31]) + local(6) + local(5),
            bytes([32]) + local(7) + local(4) + integer(0),
            bytes([33]) + local(4) + floating(1) + integer(0),
            bytes([34]) + local(4) + local(6) + literal(16) + integer(0),
            bytes([35]) + local(4) + local(7) + integer(1) + integer(0),
            bytes([14]) + local(5) + local(4),
            bytes([29]) + local(13) + local(14) + local(4),
        ]:
            with (
                self.subTest(opcode=instruction[0]),
                self.assertRaises(subprocess.CalledProcessError),
            ):
                compile_pex(
                    script(
                        instruction,
                        bytes([26]) + integer(0),
                        parameter=17,
                        parent=b"Quest",
                    )
                )


class NativeCalls(unittest.TestCase):
    def test_static_then_parent(self):
        data = script(
            bytes([25])
            + local(12)
            + local(13)
            + local(5)
            + integer(3)
            + local(4)
            + literal(16)
            + floating(1.5),
            bytes([24]) + local(2) + local(6) + integer(1) + local(5),
            bytes([26]) + local(6),
            parent=b"Helper",
            member=b"Compute",
        )
        store, module = host_module(data)
        events = []

        def static(caller, cls, size, name, length, base, count, kind):
            memory = caller.get("memory")
            events.append(
                (
                    bytes(memory.read(caller, cls, cls + size)),
                    bytes(memory.read(caller, name, name + length)),
                    count,
                    kind,
                )
            )
            records = memory.read(caller, base, base + 48)
            self.assertEqual(struct.unpack_from("<iii", records), (0, -7, 0))
            tag, ptr, length = struct.unpack_from("<iii", records, 16)
            self.assertEqual((tag, memory.read(caller, ptr, ptr + length)), (4, b"hi:"))
            self.assertEqual(struct.unpack_from("<ifi", records, 32), (1, 1.5, 0))
            return 40

        def parent(caller, receiver, member, name, length, base, count, kind):
            memory = caller.get("memory")
            events.append(
                (
                    receiver,
                    member,
                    bytes(memory.read(caller, name, name + length)),
                    count,
                    kind,
                )
            )
            return struct.unpack("<i", memory.read(caller, base + 4, base + 8))[0] + 2

        callbacks = {
            "host_call_native_static": static,
            "host_call_native_method": parent,
        }
        functions = [
            wasmtime.Func(store, item.type, callbacks[item.name], access_caller=True)
            for item in module.imports
        ]
        run = wasmtime.Instance(store, module, functions).exports(store)["run"]
        self.assertEqual(run(store, -7), 42)
        self.assertEqual(events, [(b"Helper", b"Compute", 3, 0), (2, 0, b"Run", 1, 0)])

    def test_discard_and_float_result(self):
        data = script(
            bytes([25]) + local(0) + local(13) + bytes([0]) + integer(0),
            bytes([25]) + local(0) + local(2) + local(5) + integer(0),
            bytes([26]) + local(5),
            accumulator=9,
            result=9,
        )
        store, module = host_module(data)
        tags = []

        def call(*args):
            tags.append(args[-1])
            return 0x3FC00000

        run = bind(store, module, {"host_call_native_static": call})
        self.assertEqual(run(store, 0), 1.5)
        self.assertEqual(tags, [3, 1])

    def test_rejects_malformed_calls(self):
        for call in [
            bytes([24]) + local(13) + local(5) + integer(0),
            bytes([25]) + local(1) + local(2) + local(5) + integer(0),
            bytes([25]) + local(0) + literal(2) + local(5) + integer(0),
            bytes([25]) + local(0) + local(2) + integer(1) + integer(0),
            bytes([25])
            + local(0)
            + local(2)
            + local(5)
            + integer(33)
            + integer(0) * 33,
        ]:
            with self.assertRaises(subprocess.CalledProcessError):
                compile_pex(script(call, bytes([26]) + local(4)))


class ResumableCalls(unittest.TestCase):
    def instantiate(self, data, suspend):
        store = wasmtime.Store()
        module = wasmtime.Module(store.engine, compile_pex(data, "--resumable"))
        self.assertEqual([item.name for item in module.imports], ["host_suspend_call"])
        callback = wasmtime.Func(
            store, module.imports[0].type, suspend, access_caller=True
        )
        exports = wasmtime.Instance(store, module, [callback]).exports(store)
        return store, exports["run"], exports["memory"]

    def test_wait_then_parent_preserves_frame(self):
        data = script(
            bytes([1]) + local(5) + local(4) + integer(2),
            bytes([25])
            + local(12)
            + local(13)
            + bytes([0])
            + integer(1)
            + floating(0.25),
            bytes([24]) + local(2) + local(6) + integer(1) + local(5),
            bytes([1]) + local(5) + local(5) + local(6),
            bytes([26]) + local(5),
            parent=b"Utility",
            member=b"Wait",
        )
        events = []

        def suspend(
            caller,
            static,
            receiver,
            member,
            cls,
            size,
            name,
            length,
            base,
            count,
            tag,
            dst,
        ):
            memory = caller.get("memory")
            events.append(
                (
                    static,
                    receiver,
                    member,
                    bytes(memory.read(caller, cls, cls + size)),
                    bytes(memory.read(caller, name, name + length)),
                    count,
                    tag,
                    dst,
                    struct.unpack("<iii", memory.read(caller, base, base + 12)),
                )
            )

        store, run, memory = self.instantiate(data, suspend)
        frame = 1028
        memory.write(store, struct.pack("<i", 30), frame + 12)
        self.assertEqual(run(store, frame), 1)
        self.assertEqual(
            struct.unpack("<5i", memory.read(store, frame, frame + 20)),
            (2, 0, -1, 30, 32),
        )
        self.assertEqual(run(store, frame), 1)
        self.assertEqual(
            struct.unpack("<3i", memory.read(store, frame, frame + 12)), (3, 0, 2)
        )
        memory.write(store, struct.pack("<i", 10), frame + 20)
        self.assertEqual(run(store, frame), 0)
        self.assertEqual(
            struct.unpack("<i", memory.read(store, frame + 4, frame + 8)), (42,)
        )
        self.assertEqual(
            events,
            [
                (1, 1, 0, b"Utility", b"Wait", 1, 3, -1, (1, 0x3E800000, 0)),
                (0, 2, 0, b"", b"Run", 1, 0, 2, (0, 32, 0)),
            ],
        )

    def test_invalid_resume_index_traps_before_call(self):
        data = script(
            bytes([25]) + local(0) + local(2) + local(5) + integer(0),
            bytes([26]) + local(5),
        )
        store, run, memory = self.instantiate(
            data, lambda *_: self.fail("unexpected host call")
        )
        memory.write(store, struct.pack("<i", -1), 1028)
        with self.assertRaises(wasmtime.Trap):
            run(store, 1028)

    def test_float_and_string_survive_snapshot(self):
        data = script(
            bytes([13]) + local(5) + literal(16),
            bytes([25]) + local(0) + local(2) + bytes([0]) + integer(0),
            bytes([25]) + local(0) + local(13) + bytes([0]) + integer(1) + local(5),
            bytes([26]) + local(4),
            parameter=9,
            accumulator=15,
            result=9,
        )
        strings = []

        def suspend(caller, *args):
            if args[8] == 1:
                memory = caller.get("memory")
                tag, ptr, size = struct.unpack("<iii", memory.read(caller, 0, 12))
                strings.append((tag, bytes(memory.read(caller, ptr, ptr + size))))

        store, run, memory = self.instantiate(data, suspend)
        memory.write(store, struct.pack("<f", -2.5), 1040)
        self.assertEqual(run(store, 1028), 1)
        snapshot = memory.read(store)
        store, run, memory = self.instantiate(data, suspend)
        memory.write(store, snapshot)
        self.assertEqual(run(store, 1028), 1)
        self.assertEqual(run(store, 1028), 0)
        self.assertEqual(strings, [(4, b"hi:")])
        self.assertEqual(struct.unpack("<f", memory.read(store, 1032, 1036)), (-2.5,))

    def test_state_requests_run_on_self_in_order(self):
        data = script(
            bytes([23]) + local(13) + local(14) + bytes([0]) + integer(1) + literal(16),
            bytes([23]) + local(23) + local(14) + local(5) + integer(0),
            bytes([26]) + local(5),
            parent=b"Quest",
            member=b"GoToState",
            accumulator=15,
            result=15,
        )
        events = []

        def suspend(
            caller,
            static,
            receiver,
            obj,
            cls,
            size,
            name,
            length,
            base,
            count,
            tag,
            dst,
        ):
            memory = caller.get("memory")
            method = bytes(memory.read(caller, name, name + length))
            events.append((static, receiver, obj, method, count, tag, dst))
            if count:
                kind, ptr, length = struct.unpack(
                    "<iii", memory.read(caller, base, base + 12)
                )
                self.assertEqual(
                    (kind, memory.read(caller, ptr, ptr + length)), (4, b"hi:")
                )

        store, run, memory = self.instantiate(data, suspend)
        self.assertEqual(run(store, 1028), 1)
        self.assertEqual(run(store, 1028), 1)
        memory.write(store, b"hi:", 32768)
        memory.write(store, struct.pack("<I", 0x80000003), 1044)
        self.assertEqual(run(store, 1028), 0)
        self.assertEqual(memory.read(store, 1032, 1036), struct.pack("<I", 0x80000003))
        self.assertEqual(
            events, [(0, 0, 0, b"GoToState", 1, 3, -1), (0, 0, 0, b"GetState", 0, 4, 1)]
        )

    def test_object_receiver_array_property_and_method(self):
        data = script(
            bytes([28]) + local(13) + local(4) + local(5),
            bytes([23]) + local(2) + local(4) + local(6) + integer(1) + local(5),
            bytes([26]) + local(6),
            parameter=21,
            accumulator=22,
            member=b"Actors",
        )
        events = []

        def suspend(caller, *args):
            events.append((args[1], args[2], args[9], args[10]))
            if args[8]:
                memory = caller.get("memory")
                self.assertEqual(
                    struct.unpack("<iii", memory.read(caller, 0, 12)), (6, 23, 0)
                )

        store, run, memory = self.instantiate(data, suspend)
        memory.write(store, struct.pack("<i", 17), 1040)
        self.assertEqual(run(store, 1028), 1)
        memory.write(store, struct.pack("<i", 23), 1044)
        self.assertEqual(run(store, 1028), 1)
        memory.write(store, struct.pack("<i", 42), 1048)
        self.assertEqual(run(store, 1028), 0)
        self.assertEqual(events, [(6, 17, 6, 1), (3, 17, 0, 2)])
        self.assertEqual(struct.unpack("<i", memory.read(store, 1032, 1036)), (42,))
