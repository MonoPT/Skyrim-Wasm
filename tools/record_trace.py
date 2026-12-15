"""Generate the R22 driver and extract caller-observed returns from Papyrus logs."""

import argparse
import hashlib
import json
from pathlib import Path
import re


BATCH_SIZE = 64
MIN_INT = -(2**31)
MAX_INT = 2**31 - 1
CAPTURE_ID = re.compile(r"[A-Za-z0-9_-]{1,48}")
RECORD = re.compile(
    r"SWASM_R22\|([A-Za-z0-9_-]{1,48})\|([0-9]+)\|(Sum|Affine)\|(-?[0-9]+)\|(-?[0-9]+)\s*$"
)


def load_manifest(path):
    manifest = json.loads(path.read_text(encoding="utf-8-sig"))
    digest = manifest["pex_sha256"]

    if not isinstance(digest, str) or not re.fullmatch(r"[a-f0-9]{64}", digest):
        raise ValueError("Invalid manifest PEX digest")

    cases = manifest["calls"]

    if not 1 <= len(cases) <= 4096:
        raise ValueError("Expected 1 to 4096 capture cases")

    seen = set()

    for case in cases:
        name, value = case["function"], case["input"]

        if name not in ("Sum", "Affine") or type(value) is not int:
            raise ValueError("Expected a Sum or Affine integer call")

        if not MIN_INT <= value <= MAX_INT or (name, value) in seen:
            raise ValueError("Out-of-range or duplicate capture input")

        seen.add((name, value))

    return digest, cases


def generate_driver(cases):
    lines = [
        "Scriptname R22Capture",
        "",
        "Function RunBatch(Int batch, String captureId) Global",
    ]
    batches = range(0, len(cases), BATCH_SIZE)

    for batch in range(len(batches)):
        branch = "If" if batch == 0 else "ElseIf"
        lines.extend(
            [f"    {branch} batch == {batch}", f"        Batch{batch}(captureId)"]
        )

    lines.extend(["    EndIf", "EndFunction"])

    for batch, start in enumerate(batches):
        lines.extend(["", f"Function Batch{batch}(String captureId) Global"])

        for index, case in enumerate(cases[start : start + BATCH_SIZE], start):
            value = case["input"]
            if value == MIN_INT:
                literal = "MinimumInt()"
            elif value == MAX_INT:
                literal = "MaximumInt()"
            else:
                literal = str(value)
            lines.append(f"    Record{case['function']}(captureId, {index}, {literal})")

        lines.append("EndFunction")

    for name in sorted({case["function"] for case in cases}):
        lines.extend(
            [
                "",
                f"Function Record{name}(String captureId, Int ordinal, Int value) Global",
                f"    Int result = Probe.{name}(value)",
                f'    Debug.Trace("SWASM_R22|" + captureId + "|" + ordinal + "|{name}|" + value + "|" + result, 0)',
                "EndFunction",
            ]
        )

    if any(case["input"] == MIN_INT for case in cases):
        lines.extend(
            [
                "",
                "Int Function MinimumInt() Global",
                "    Int half = 0 - 1073741824",
                "    Return half + half",
                "EndFunction",
            ]
        )

    if any(case["input"] == MAX_INT for case in cases):
        lines.extend(
            [
                "",
                "Int Function MaximumInt() Global",
                "    Int half = 1073741824",
                "    Return half + 1073741823",
                "EndFunction",
            ]
        )

    return "\n".join(lines) + "\n"


def observed_returns(lines, cases, capture_id):
    if not CAPTURE_ID.fullmatch(capture_id):
        raise ValueError("Invalid capture ID")

    results = {}
    prefix = f"SWASM_R22|{capture_id}|"

    for line in lines:
        if prefix not in line:
            continue

        match = RECORD.search(line)

        if match is None or match[1] != capture_id:
            raise ValueError("Malformed capture record")

        index, name, value, result = (
            int(match[2]),
            match[3],
            int(match[4]),
            int(match[5]),
        )

        if index >= len(cases) or index in results or not MIN_INT <= result <= MAX_INT:
            raise ValueError("Unknown or duplicate ordinal or out-of-range return")

        if (name, value) != (cases[index]["function"], cases[index]["input"]):
            raise ValueError("Captured call does not match the manifest ordinal")

        results[index] = result

    if len(results) != len(cases):
        raise ValueError(f"Incomplete capture: {len(results)} of {len(cases)} returns")

    return [
        {
            "function": case["function"],
            "input": case["input"],
            "result": results[index],
            "errors": None,
            "effects": None,
            "completions": None,
        }
        for index, case in enumerate(cases)
    ]


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    generate = commands.add_parser("generate")
    generate.add_argument("manifest", type=Path)
    generate.add_argument("output", type=Path)
    extract = commands.add_parser("extract")
    extract.add_argument("manifest", type=Path)
    extract.add_argument("log", type=Path)
    extract.add_argument("output", type=Path)
    extract.add_argument("--capture-id", required=True)
    extract.add_argument("--pex", type=Path, required=True)
    extract.add_argument("--dll", type=Path, required=True)
    extract.add_argument("--runtime", required=True)
    extract.add_argument("--revision", required=True)
    options = parser.parse_args()
    digest, cases = load_manifest(options.manifest)

    if options.command == "generate":
        with options.output.open("x", encoding="utf-8") as output:
            output.write(generate_driver(cases))
        print(f"Generated {(len(cases) + BATCH_SIZE - 1) // BATCH_SIZE} batches")
        return

    if sha256(options.pex) != digest:
        raise ValueError(
            "Effective Probe.pex digest does not match the capture manifest"
        )

    with options.log.open(encoding="utf-8-sig") as log:
        calls = observed_returns(log, cases, options.capture_id)

    report = {
        "runtime": options.runtime,
        "revision": options.revision,
        "capture_id": options.capture_id,
        "pex_sha256": digest,
        "openpapyrus_sha256": sha256(options.dll),
        "calls": calls,
    }

    with options.output.open("x", encoding="utf-8") as output:
        json.dump(report, output, indent=4)
        output.write("\n")


if __name__ == "__main__":
    main()
