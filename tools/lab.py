"""Developer commands for the checked, self-authored Phase B fixture."""

import argparse
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess
import sys
import time

import wasmtime

from pex_info import Inspector


ROOT = Path(__file__).resolve().parents[1]
PHASE_B = ROOT / "docs/research/phase-b"
OUTPUT = ROOT / "build/fixtures"
EXECUTABLE = (
    ROOT / "build/bin" / ("replay.exe" if sys.platform == "win32" else "replay")
)

sys.path.insert(0, str(PHASE_B))

from compiler import Ineligible, lower  # noqa: E402
from pex import Reader, fixture  # noqa: E402
from reference import interpret  # noqa: E402


def compile_rust_pex(pex_path, function_name):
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
            str(pex_path),
            "--function",
            function_name,
        ],
        cwd=ROOT,
        stderr=subprocess.PIPE,
        timeout=120,
    )


def inspect_pex(path):
    if path.stat().st_size > 4 * 1024 * 1024:
        raise ValueError("PEX exceeds the 4 MiB inspection limit")

    data = path.read_bytes()
    report = {
        "scripts": Inspector(data).read(),
        "translation": {},
        "rust_translation": {},
    }

    try:
        _, functions = Reader(data).read()
    except ValueError as error:
        report["translation"] = {"excluded": str(error)}
    else:
        for function in functions:
            try:
                lower(function)
            except Ineligible as error:
                status = str(error)
            else:
                status = "accepted by the experimental translator"

            report["translation"][function.name] = status

            try:
                compile_rust_pex(path, function.name)
            except subprocess.CalledProcessError:
                rust_status = "rejected by the Rust compiler"
            else:
                rust_status = "accepted by the Rust compiler"

            report["rust_translation"][function.name] = rust_status

    print(json.dumps(report, indent=4))


def arguments():
    randomizer = random.Random(42)
    affine = [randomizer.randint(-1000000, 1000000) for _ in range(2000)]

    return {
        "Sum": [*range(-64, 257), 1000, 10000, 65536],
        "Affine": [*affine, -2147483648, 2147483647],
    }


def prepare(data):
    owner, functions = Reader(data).read()

    if (owner, functions) != Reader(fixture()).read():
        raise ValueError(
            "The reference interpreter accepts only the checked Probe fixture"
        )

    OUTPUT.mkdir(parents=True, exist_ok=True)
    pex_path = OUTPUT / "Probe.pex"
    pex_path.write_bytes(data)

    by_name = {function.name: function for function in functions}
    results = {}

    for name, inputs in arguments().items():
        function = by_name[name]
        binary = lower(function)
        (OUTPUT / f"{name}.wasm").write_bytes(binary)
        rust_binary = compile_rust_pex(pex_path, name)
        (OUTPUT / f"{name}.rust.wasm").write_bytes(rust_binary)

        rows = []

        for value in inputs:
            expected = interpret(function, value)
            rows.append(f"{value} {expected}\n")
            results[name, value] = expected

        (OUTPUT / f"{name}.txt").write_text("".join(rows))

    manifest = {
        "pex_sha256": hashlib.sha256(data).hexdigest(),
        "calls": [{"function": name, "input": value} for name, value in results],
    }
    (OUTPUT / "trace-input.json").write_text(json.dumps(manifest, indent=4))

    return results


def compare_native(name, cases):
    module = OUTPUT / f"{name}.wasm"
    rust_module = OUTPUT / f"{name}.rust.wasm"

    print(f"Checking {name}", flush=True)
    subprocess.run([EXECUTABLE, module, cases], check=True, timeout=30)
    if rust_module.exists():
        print(f"Checking {name} (Rust compiler)", flush=True)
        subprocess.run([EXECUTABLE, rust_module, cases], check=True, timeout=30)


def compare_trace(path, expected, openpapyrus_dll=None):
    trace = json.loads(path.read_text(encoding="utf-8-sig"))
    digest = hashlib.sha256((OUTPUT / "Probe.pex").read_bytes()).hexdigest()

    identity = (trace["runtime"], trace["revision"])

    if trace["pex_sha256"] != digest or not all(
        isinstance(item, str) and item.strip() for item in identity
    ):
        raise ValueError("Missing VM identity or mismatched PEX digest")

    if openpapyrus_dll is not None:
        dll_digest = hashlib.file_digest(openpapyrus_dll, "sha256").hexdigest()

        if trace.get("openpapyrus_sha256") != dll_digest:
            raise ValueError("Missing or mismatched OpenPapyrus DLL digest")

    seen = set()
    rows = {"Sum": [], "Affine": []}

    for record in trace["calls"]:
        key = record["function"], record["input"]

        if type(record["input"]) is not int or key not in expected or key in seen:
            raise ValueError(f"Unknown or duplicate call {key}")

        if type(record["result"]) is not int or record["result"] != expected[key]:
            raise ValueError(f"VM result mismatch at {key}")

        if (
            record["errors"] != []
            or record["effects"] != []
            or type(record["completions"]) is not int
            or record["completions"] != 1
        ):
            raise ValueError(f"Unexpected VM behavior at {key}")

        seen.add(key)
        rows[key[0]].append(f"{key[1]} {record['result']}\n")

    if seen != set(expected):
        raise ValueError("Incomplete VM trace")

    for name, lines in rows.items():
        cases = OUTPUT / f"{name}-trace.txt"
        cases.write_text("".join(lines))
        compare_native(name, cases)


def benchmark():
    engine = wasmtime.Engine()
    store = wasmtime.Store(engine)
    module = wasmtime.Module(engine, (OUTPUT / "Sum.wasm").read_bytes())
    run = wasmtime.Instance(store, module, []).exports(store)["run"]

    rows = ["iterations,batch,ns_per_call"]

    for limit in (1, 16, 256, 4096):
        expected = limit * (limit - 1) // 2
        samples = []

        for batch in range(12):
            start = time.perf_counter_ns()

            for _ in range(500):
                if run(store, limit) != expected:
                    raise ValueError("Unexpected benchmark result")

            elapsed = time.perf_counter_ns() - start

            if batch:
                samples.append(elapsed / 500)
                rows.append(f"{limit},{batch},{samples[-1]}")

        print(
            f"Sum({limit}) median {statistics.median(samples):.0f} ns including Python entry"
        )

    (OUTPUT / "timing.csv").write_text("\n".join(rows) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "command", choices=["inspect-pex", "prepare", "compare", "benchmark", "trace"]
    )
    parser.add_argument("path", nargs="?", type=Path)
    parser.add_argument(
        "--openpapyrus-dll", type=Path, help="Verify trace identity against this DLL"
    )
    options = parser.parse_args()

    if options.openpapyrus_dll is not None and options.command != "trace":
        parser.error("--openpapyrus-dll requires the trace command")

    if options.command in ("inspect-pex", "trace") and not options.path:
        parser.error("Supply an input file")

    if options.command == "inspect-pex":
        inspect_pex(options.path)
        return

    data = fixture()

    if options.command == "trace":
        data = options.path.with_name("Probe.pex").read_bytes()
    elif options.command == "prepare" and options.path is not None:
        data = options.path.read_bytes()

    expected = prepare(data)

    if options.command == "compare":
        for name in arguments():
            compare_native(name, OUTPUT / f"{name}.txt")
    elif options.command == "benchmark":
        benchmark()
    elif options.command == "trace":
        if options.openpapyrus_dll is None:
            compare_trace(options.path, expected)
        else:
            with options.openpapyrus_dll.open("rb") as dll:
                compare_trace(options.path, expected, openpapyrus_dll=dll)


if __name__ == "__main__":
    main()
