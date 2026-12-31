"""Synthetic log checks only. These tests never launch the game."""

import unittest

from tools.check_rust_probe import verify

PLUGIN = """Skyrim-Wasm: loaded Skyrim-Wasm.ini (enabled=1, allow=1, deny=0).
Skyrim-Wasm: selected Rust compiler for RustPortProbe.Run.
SWASM_RUST|RETURN|35|42
SWASM_RUST|RETURN|-7|0
SWASM_RUST|RETURN|0|7
"""
CALLER = """[time] SWASM_RUST|BEGIN
[time] SWASM_RUST|35|42
[time] SWASM_RUST|-7|0
[time] SWASM_RUST|0|7
[time] SWASM_RUST|END
"""


class ProbeLogTests(unittest.TestCase):
    def test_synthetic_complete_run(self):
        verify(PLUGIN, CALLER)

    def test_rejects_fallback_and_incomplete_evidence(self):
        for log in [
            PLUGIN.replace("selected Rust", "fallback"),
            PLUGIN.replace("allow=1", "allow=0"),
            PLUGIN.replace("35|42", "35|41"),
            PLUGIN.split("SWASM_RUST")[0],
            PLUGIN + PLUGIN,
            PLUGIN + "Skyrim-Wasm: unsupported RustPortProbe body, keeping C++ module.",
            PLUGIN
            + "Skyrim-Wasm: G08 execution failed for RustPortProbe.Run (aborting)",
        ]:
            with self.subTest(log=log), self.assertRaises(ValueError):
                verify(log, CALLER)

    def test_rejects_wrong_or_repeated_caller_results(self):
        for log in [CALLER + CALLER, CALLER.replace("-7|0", "-7|1"), CALLER[:-5]]:
            with self.subTest(log=log), self.assertRaises(ValueError):
                verify(PLUGIN, log)
