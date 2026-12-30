"""Compare the deferred probe's native and Papyrus logs from one fresh session."""

import argparse
from pathlib import Path

CASES = [(35, 42), (-7, 0), (0, 7)]
SELECTION = "Skyrim-Wasm: selected Rust compiler for RustPortProbe.Run."
CONFIG = "Skyrim-Wasm: loaded Skyrim-Wasm.ini (enabled=1, allow=1, deny=0)."


def verify(plugin, papyrus):
    lines = plugin.splitlines()
    failures = (
        "unsupported RustPortProbe body",
        "failed for RustPortProbe.Run",
        "skipped RustPortProbe.Run",
    )
    if any(marker in plugin for marker in failures):
        raise ValueError("Probe fell back, was skipped or failed")
    if lines.count(CONFIG) != 1 or lines.count(SELECTION) != 1:
        raise ValueError("Expected one probe configuration and one Rust selection")

    records = [line for line in lines if "SWASM_RUST|" in line]
    expected = [f"SWASM_RUST|RETURN|{value}|{result}" for value, result in CASES]
    if records != expected or not lines.index(CONFIG) < lines.index(
        SELECTION
    ) < lines.index(expected[0]):
        raise ValueError(
            "Rust completions are missing, duplicated, reordered or incorrect"
        )

    markers = [
        line.split("SWASM_RUST|", 1)[1].strip()
        for line in papyrus.splitlines()
        if "SWASM_RUST|" in line
    ]
    expected = ["BEGIN", *(f"{value}|{result}" for value, result in CASES), "END"]
    if markers != expected:
        raise ValueError(
            "Caller did not observe exactly one complete, correct sequence"
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("plugin", type=Path)
    parser.add_argument("papyrus", type=Path)
    args = parser.parse_args()
    try:
        verify(
            args.plugin.read_text(encoding="utf-8-sig", errors="replace"),
            args.papyrus.read_text(encoding="utf-8-sig", errors="replace"),
        )
    except (OSError, ValueError) as error:
        parser.error(str(error))

    print("Rust and caller logs agree on all three returns.")


if __name__ == "__main__":
    main()
