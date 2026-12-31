import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import wasmtime

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import lab  # noqa: E402
from dependencies import verify  # noqa: E402
from pex_info import Inspector, OPCODES  # noqa: E402
from verify_fixtures import check_phase_e  # noqa: E402


class InspectorTests(unittest.TestCase):
    def test_instruction_shapes(self):
        self.assertEqual(len(OPCODES), 36)

        for code, (name, arity) in enumerate(OPCODES):
            with self.subTest(opcode=name):
                operands = bytes(arity)

                if code in (20, 21, 22):
                    operands = bytes(arity - 1) + bytes.fromhex("03 00000001")

                if code in (23, 24, 25):
                    operands += bytes.fromhex("03 00000001 00")

                reader = Inspector(bytes([code]) + operands)
                row = reader.instruction(0, 1)

                self.assertEqual(row["op"], name)
                self.assertEqual(reader.stream.read(), b"")

    def test_real_loop(self):
        script = Inspector(lab.fixture()).read()[0]
        functions = script["states"][0]["functions"]
        loop = next(item for item in functions if item["name"] == "Sum")

        self.assertEqual(loop["instructions"][3]["target"], 9)
        self.assertEqual(loop["instructions"][8]["target"], 2)

    def test_truncation(self):
        data = lab.fixture()

        for size in range(len(data)):
            with self.assertRaises(ValueError):
                Inspector(data[:size]).read()

    def test_invalid_operation(self):
        for encoded in ("24", "14 03 ffffffff", "19 00 00 00 03 ffffffff"):
            with self.assertRaises(ValueError):
                Inspector(bytes.fromhex(encoded)).instruction(0, 1)


class PhaseEFixtureTests(unittest.TestCase):
    def setUp(self):
        # Reduced snapshot of Caprica 0.3.0's decoded Phase E fixtures.
        def decoded_function(name, parameters, code):
            return {
                "name": name,
                "parameters": parameters,
                "result": "Int",
                "global": True,
                "native": False,
                "instructions": [
                    {
                        "op": opcode,
                        "operands": [
                            {"identifier": value} if isinstance(value, str) else value
                            for value in operands
                        ],
                    }
                    for opcode, operands in code
                ],
            }

        def decoded_call(name, owner, target, parameters, arguments):
            return decoded_function(
                name,
                parameters,
                [
                    ("CALLSTATIC", [owner, target, "::temp0", *arguments]),
                    ("ASSIGN", ["result", "::temp0"]),
                    ("IADD", ["::temp0", "result", 1]),
                    ("RETURN", ["::temp0"]),
                ],
            )

        self.baseline = decoded_call("Baseline", "phaseECaller", "Original", [], [])
        self.control_call = decoded_call("Control", "phaseEControl", "Original", [], [])
        self.nested = decoded_call(
            "Nested", "probe", "Affine", [("value", "Int")], ["value"]
        )
        caller_original = decoded_function("Original", [], [("RETURN", [7])])
        self.control_original = decoded_function("Original", [], [("RETURN", [7])])
        self.caller = {
            "name": "PhaseECaller",
            "states": [
                {
                    "name": "",
                    "functions": [
                        self.baseline,
                        self.control_call,
                        self.nested,
                        caller_original,
                    ],
                }
            ],
        }
        self.control = {
            "name": "PhaseEControl",
            "states": [{"name": "", "functions": [self.control_original]}],
        }

    def test_decoded_phase_e_calls(self):
        check_phase_e(self.caller, self.control)

    def test_wrong_control_owner(self):
        self.control_call["instructions"][0]["operands"][0] = {
            "identifier": "phaseECaller"
        }

        with self.assertRaisesRegex(
            ValueError,
            r"PhaseECaller\.Control: expected call to phaseEControl\.Original",
        ):
            check_phase_e(self.caller, self.control)

    def test_missing_increment(self):
        del self.baseline["instructions"][2]
        self.baseline["instructions"][2]["operands"][0] = {"identifier": "result"}

        with self.assertRaisesRegex(
            ValueError, r"PhaseECaller\.Baseline: expected increment"
        ):
            check_phase_e(self.caller, self.control)

    def test_wrong_nested_argument(self):
        self.nested["instructions"][0]["operands"][-1] = 16

        with self.assertRaisesRegex(
            ValueError, r"PhaseECaller\.Nested: expected call to probe\.Affine"
        ):
            check_phase_e(self.caller, self.control)

    def test_control_original_is_global(self):
        self.control_original["global"] = False

        with self.assertRaisesRegex(
            ValueError,
            r"PhaseEControl\.Original: expected a scripted global Int function",
        ):
            check_phase_e(self.caller, self.control)


class ReplayTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name)

    def test_fixed_guest_contract(self):
        fixture = Path(__file__).with_name("fixtures") / "fixed_return.wat"
        fixed_module = self.folder / "fixed_return.wasm"
        fixed_module.write_bytes(wasmtime.wat2wasm(fixture.read_text(encoding="utf-8")))

        cases = self.folder / "cases.txt"
        cases.write_text("0 41\n", encoding="utf-8")

        def run_module(module):
            return subprocess.run(
                [lab.EXECUTABLE, module, cases],
                capture_output=True,
                text=True,
                encoding="utf-8",
                timeout=10,
            )

        def assert_fixed_return():
            result = run_module(fixed_module)

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, "1 native comparisons passed\n")
            self.assertEqual(result.stderr, "")

        assert_fixed_return()

        failure_cases = (
            (
                "missing_export",
                """
                (module
                    (func (param i32) (result i32)
                        i32.const 41
                    )
                )
                """,
                "Missing export run",
            ),
            (
                "wrong_signature",
                """
                (module
                    (func (export "run") (param i32) (result i64)
                        i64.const 41
                    )
                )
                """,
                "Expected an i32 result",
            ),
            (
                "deliberate_trap",
                """
                (module
                    (func (export "run") (param i32) (result i32)
                        unreachable
                    )
                )
                """,
                "wasm `unreachable` instruction executed",
            ),
            (
                "fuel_exhaustion",
                """
                (module
                    (func (export "run") (param i32) (result i32)
                        (loop $repeat
                            br $repeat
                        )
                        unreachable
                    )
                )
                """,
                "all fuel consumed by WebAssembly",
            ),
        )

        for name, source, diagnostic in failure_cases:
            with self.subTest(case=name):
                module = self.folder / f"{name}.wasm"
                module.write_bytes(wasmtime.wat2wasm(source))

                result = run_module(module)

                self.assertNotEqual(result.returncode, 0)
                self.assertIn(diagnostic, result.stderr)
                self.assertEqual(result.stdout, "")

        assert_fixed_return()

    def test_mismatch_and_invalid_input(self):
        module = self.folder / "identity.wasm"
        source = '(module (func (export "run") (param i32) (result i32) local.get 0))'
        module.write_bytes(wasmtime.wat2wasm(source))

        cases = self.folder / "cases.txt"

        for text, reason in [
            ("1 2", "Result mismatch"),
            ("1 1 extra", "Expected two signed integers"),
            ("", "Missing or unreadable cases"),
        ]:
            cases.write_text(text)
            result = subprocess.run(
                [lab.EXECUTABLE, module, cases], capture_output=True, timeout=10
            )

            self.assertNotEqual(result.returncode, 0)
            self.assertIn(reason, result.stderr.decode())

    def test_corrupt_archive(self):
        archive = self.folder / "bad.zip"
        archive.write_bytes(b"changed")

        with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
            verify(archive, hashlib.sha256(b"original").hexdigest())

    def test_trace_contract(self):
        with patch.object(lab, "OUTPUT", self.folder):
            expected = lab.prepare(lab.fixture())
            calls = [
                {
                    "function": name,
                    "input": value,
                    "result": result,
                    "errors": [],
                    "effects": [],
                    "completions": 1,
                }
                for (name, value), result in expected.items()
            ]
            trace = {
                "runtime": "synthetic",
                "revision": "test",
                "pex_sha256": hashlib.sha256(lab.fixture()).hexdigest(),
                "calls": calls,
            }

            path = self.folder / "trace.json"
            path.write_text(json.dumps(trace))
            lab.compare_trace(path, expected)

            dll = self.folder / "OpenPapyrus.dll"
            dll.write_bytes(b"synthetic-dll")
            dll_digest = hashlib.sha256(dll.read_bytes()).hexdigest()

            for digest in (None, "wrong", dll_digest):
                report = trace.copy()

                if digest is not None:
                    report["openpapyrus_sha256"] = digest

                path.write_text(json.dumps(report))

                with dll.open("rb") as binary:
                    if digest == dll_digest:
                        lab.compare_trace(path, expected, openpapyrus_dll=binary)
                    else:
                        with self.assertRaisesRegex(
                            ValueError, "OpenPapyrus DLL digest"
                        ):
                            lab.compare_trace(path, expected, openpapyrus_dll=binary)

            for change in [
                {"calls": calls[:-1]},
                {"calls": calls + [calls[0]]},
                {"pex_sha256": "wrong"},
                {"calls": [calls[0] | {"result": 99}]},
                {"calls": [calls[0] | {"errors": ["unexpected"]}]},
                {"calls": [calls[0] | {"effects": ["write"]}]},
                {"calls": [calls[0] | {"completions": 2}]},
            ]:
                path.write_text(json.dumps(trace | change))

                with self.assertRaises(ValueError):
                    lab.compare_trace(path, expected)

    def test_prepare_and_compare_include_rust_compiler(self):
        with patch.object(lab, "OUTPUT", self.folder):
            expected = lab.prepare(lab.fixture())
            for name in ("Sum", "Affine"):
                rust_wasm = self.folder / f"{name}.rust.wasm"
                self.assertTrue(rust_wasm.is_file())
                self.assertGreater(rust_wasm.stat().st_size, 0)
                lab.compare_native(name, self.folder / f"{name}.txt")
            self.assertEqual(expected[("Sum", 10)], 45)
