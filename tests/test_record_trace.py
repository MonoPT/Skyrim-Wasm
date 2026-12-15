import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from record_trace import (  # noqa: E402
    BATCH_SIZE,
    MIN_INT,
    generate_driver,
    load_manifest,
    observed_returns,
)


class TraceRecorderTests(unittest.TestCase):
    def setUp(self):
        self.cases = [
            {"function": "Sum", "input": 1},
            {"function": "Affine", "input": MIN_INT},
        ]
        self.lines = [
            "[12:00:00] SWASM_R22|run-a|1|Affine|-2147483648|2147483641\n",
            "[12:00:01] SWASM_R22|run-b|0|Sum|1|0\n",
            "[12:00:02] SWASM_R22|run-a|0|Sum|1|0\n",
        ]

    def test_driver_batches_and_signed_minimum(self):
        cases = [{"function": "Sum", "input": value} for value in range(BATCH_SIZE)]
        source = generate_driver([*cases, self.cases[1]])

        self.assertIn("ElseIf batch == 1", source)
        self.assertIn(f"RecordAffine(captureId, {BATCH_SIZE}, MinimumInt())", source)
        self.assertIn("Int result = Probe.Affine(value)", source)
        self.assertIn('ordinal + "|Affine|" + value', source)

    def test_returns_keep_vm_evidence_unset(self):
        calls = observed_returns(self.lines, self.cases, "run-a")

        self.assertEqual([call["result"] for call in calls], [0, 2147483641])

        for call in calls:
            self.assertIsNone(call["errors"])
            self.assertIsNone(call["effects"])
            self.assertIsNone(call["completions"])

    def test_rejects_incomplete_duplicate_and_wrong_calls(self):
        for lines, reason in [
            (self.lines[:-1], "Incomplete"),
            ([*self.lines, self.lines[0]], "duplicate ordinal"),
            (
                [self.lines[0], self.lines[-1].replace("|Sum|1|", "|Sum|2|")],
                "does not match",
            ),
            (["SWASM_R22|run-a|bad\n"], "Malformed"),
        ]:
            with self.subTest(reason=reason):
                with self.assertRaisesRegex(ValueError, reason):
                    observed_returns(lines, self.cases, "run-a")

    def test_rejects_duplicate_manifest_inputs(self):
        with tempfile.TemporaryDirectory() as folder:
            manifest = Path(folder) / "trace-input.json"
            manifest.write_text(
                json.dumps({"pex_sha256": "a" * 64, "calls": self.cases * 2}),
                encoding="utf-8",
            )

            with self.assertRaisesRegex(ValueError, "duplicate capture input"):
                load_manifest(manifest)
