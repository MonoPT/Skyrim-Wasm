"""Generate three copies of one fixture and a single manual quest caller."""

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "tests" / "validation"
SCRIPTS = {"VM": "BatchVM", "CPP": "BatchCpp", "RUST": "BatchRust"}
QUEST = "PhaseEBaselineQuest"

# Keep repeated calls separate so missing or extra completions are detectable.
CASES = [
    ("C01", "Arithmetic", "11, 4", "6"),
    ("C02", "Branch", "10", "55"),
    ("C03", "Branch", "-7", "7"),
    ("C04", "Mixed", "3.25, True", "-7"),
    ("C05", "Mixed", "3.25, False", "7"),
    ("C06", "Wrap", "2147483647", "-2147483648"),
    ("C07", "Ordering", "2147483647, -1", "1"),
    ("D01", "JoinText", '"abc"', "abcabcabc!"),
    ("D02", "JoinText", '""', "empty:"),
    ("E01", "Numbers", "9", "17"),
    ("E02", "OtherArrays", "4.5", "5"),
    ("E03", "PassArray", "inputValues", "42"),
    ("E04", "ObjectList", "Self", "1"),
    ("F01", "BatchProperty", "42", "42"),
    ("F02", "BatchMembers", "", "42"),
    ("F03", "BatchReceiver", "Self", "0"),
    ("G01", "Nested", "20", "42"),
    ("G02", "BatchParentCall", "", "42"),
    ("A08", "ConvertText", '"42"', "42"),
    ("H01", "WaitLoop", '"held"', "held-xx"),
    *((f"J{i:02}", "Branch", "32", "528") for i in range(1, 13)),
    ("C08", "Guard", "12, 0", "0"),
    ("G03", "BatchState", "", "Measured"),
]


def cases():
    for label, method, arguments, expected in CASES:
        targets = SCRIPTS
        if method.startswith("Batch"):
            targets = {"RUST": QUEST}

        for backend, script in targets.items():
            yield f"{label}-{backend}", script, method, arguments, expected


def caller():
    lines = []
    for key, script, method, arguments, _ in cases():
        prefix = "" if script == QUEST else script + "."
        expression = f"{prefix}{method}({arguments})"
        lines.append(f'Debug.Trace("B25|START|{key}")')

        if method == "PassArray":
            lines.extend(
                [
                    "inputValues = new Int[2]",
                    "inputValues[1] = 41",
                    f"outputValues = {expression}",
                ]
            )
            expression = "outputValues[0]"

        lines.append(f'Debug.Trace("B25|VALUE|{key}|" + {expression})')
        lines.append("")

    template = (SOURCE / f"{QUEST}.psc").read_text()
    body = "\n".join("    " + line if line else "" for line in lines)
    return template.replace("    ; GENERATED CASES", body)


def generate(directory):
    template = (SOURCE / "BatchRust.psc").read_text()
    for script in SCRIPTS.values():
        source = template.replace("Scriptname BatchRust", f"Scriptname {script}")
        (directory / f"{script}.psc").write_text(source, encoding="ascii")

    (directory / f"{QUEST}.psc").write_text(caller(), encoding="ascii")


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
