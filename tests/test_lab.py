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


class ReplayTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name)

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
