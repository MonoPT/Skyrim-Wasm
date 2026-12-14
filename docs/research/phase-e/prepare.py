"""Generate Windows test inputs from a freshly compiled, self-authored Probe.pex."""

from pathlib import Path
import sys

from compiler import Ineligible, lower
from pex import Reader, fixture
from reference import interpret


folder = Path(sys.argv[1])
compiled = (folder / "Probe.pex").read_bytes()
owner, functions = Reader(compiled).read()

if (owner, functions) != Reader(fixture()).read():
    raise ValueError("unexpected Papyrus instructions or signatures")

by_name = {function.name: function for function in functions}

for name in ("Divide", "Indirect"):
    try:
        lower(by_name[name])
    except Ineligible:
        continue

    raise AssertionError(f"unexpected selection of {name}")

arguments = {
    "Sum": [-1, 0, 1, 2, 10, 64, 4096],
    "Affine": [-2147483648, -1, 0, 1, 2, 715827883, 2147483647],
}

for name, cases in arguments.items():
    function = by_name[name]
    (folder / f"{name}.wasm").write_bytes(lower(function))

    with (folder / f"{name}.txt").open("w") as output:
        for argument in cases:
            expected = interpret(function, argument)
            print(argument, expected, file=output)

print("Decoded fixture matched. Prepared Sum and Affine. Rejected Divide and Indirect.")

caller = (folder / "PhaseECaller.pex").read_bytes()
script, methods = Reader(caller).read()
nested = next(method for method in methods if method.name == "Nested")

expected_code = (
    ("static", "probe", "Affine", "::temp0", "value"),
    ("assign", "result", "::temp0"),
    ("add", "::temp0", "result", 1),
    ("return", "::temp0"),
)

if script != "PhaseECaller" or nested.code != expected_code:
    raise ValueError("unexpected nested caller")

if interpret(by_name["Affine"], 16) != 41:
    raise ValueError("unexpected callee result")

print("Verified call, assignment, increment and return in the caller PEX.")

control = (folder / "PhaseEControl.pex").read_bytes()
control_name, controls = Reader(control).read()

if control_name != "PhaseEControl":
    raise ValueError("unexpected control script")

for group in (methods, controls):
    original = next(method for method in group if method.name == "Original")

    if original.parameters or original.code != (("return", 7),):
        raise ValueError("expected a zero-argument function returning seven")

targets = {"Baseline": "phaseECaller", "Control": "phaseEControl"}

for name, target in targets.items():
    method = next(item for item in methods if item.name == name)
    call = ("static", target, "Original", "::temp0")

    if method.code != (call, *expected_code[1:]):
        raise ValueError(f"unexpected call sequence in {name}")

print("Baseline and control call distinct zero-argument functions returning seven.")
