"""Check compiler output for the R24, R25 and Phase E probes without executing it."""

from pathlib import Path
import sys

from pex_info import Inspector


def read(folder, name):
    scripts = Inspector((folder / f"{name}.pex").read_bytes()).read()

    if len(scripts) != 1 or scripts[0]["name"] != name:
        raise ValueError(f"Expected one object named {name}")

    return scripts[0]


def global_int_function(script, name, parameters):
    label = f"{script['name']}.{name}"
    matches = [
        function
        for state in script["states"]
        if state["name"] == ""
        for function in state["functions"]
        if function["name"] == name
    ]

    if len(matches) != 1:
        raise ValueError(f"{label}: expected one function in the default state")

    function = matches[0]

    if (
        not function["global"]
        or function["native"]
        or function["result"] != "Int"
        or function["parameters"] != parameters
    ):
        raise ValueError(
            f"{label}: expected a scripted global Int function with parameters {parameters}"
        )

    return function


def require_code(label, instructions, expected):
    for index, (opcode, operands, description) in enumerate(expected):
        if index >= len(instructions):
            raise ValueError(f"{label}: expected {description}")

        instruction = instructions[index]
        actual = instruction["operands"]

        # Python considers bool and float equal to some ints, but PEX distinguishes their tags.
        if (
            instruction["op"] != opcode
            or len(actual) != len(operands)
            or any(
                type(value) is not type(wanted) or value != wanted
                for value, wanted in zip(actual, operands)
            )
        ):
            raise ValueError(f"{label}: expected {description}")

    if len(instructions) != len(expected):
        raise ValueError(f"{label}: unexpected instructions after return")


def identifier(name):
    return {"identifier": name}


def check_phase_e(caller, control):
    for script, name in ((caller, "PhaseECaller"), (control, "PhaseEControl")):
        if script["name"] != name:
            raise ValueError(f"Expected Phase E object {name}")

        original = global_int_function(script, "Original", [])
        require_code(
            f"{name}.Original", original["instructions"], [("RETURN", [7], "return 7")]
        )

    temporary = identifier("::temp0")
    result = identifier("result")
    after_call = [
        ("ASSIGN", [result, temporary], "assignment of the call result"),
        ("IADD", [temporary, result, 1], "increment of the call result by one"),
        ("RETURN", [temporary], "return of the incremented result"),
    ]

    for name, owner, callee, parameters in (
        ("Baseline", "phaseECaller", "Original", []),
        ("Control", "phaseEControl", "Original", []),
        ("Nested", "probe", "Affine", [("value", "Int")]),
    ):
        function = global_int_function(caller, name, parameters)
        arguments = [identifier(parameter) for parameter, _ in parameters]
        call = [identifier(owner), identifier(callee), temporary, *arguments]
        require_code(
            f"PhaseECaller.{name}",
            function["instructions"],
            [
                (
                    "CALLSTATIC",
                    call,
                    f"call to {owner}.{callee} with the declared arguments",
                ),
                *after_call,
            ],
        )


def check(folder):
    base = read(folder, "ValueBase")
    child = read(folder, "ValueChild")

    if child["parent"] != base["name"]:
        raise ValueError("Missing inheritance")

    prop = base["properties"][0]

    if prop["name"] != "Counter" or prop.get("backing") != "::Counter_var":
        raise ValueError("Unexpected auto property")

    readers = {
        state["name"]
        for state in base["states"]
        if any(f["name"] == "Read" for f in state["functions"])
    }

    if readers != {"", "Active"}:
        raise ValueError("Expected both Read implementations")

    functions = {item["name"]: item for item in child["states"][0]["functions"]}

    for name, required in {
        "Read": {"CALLPARENT"},
        "Compare": {"CMP_EQ"},
        "Exercise": {
            "ARRAY_CREATE",
            "ASSIGN",
            "ARRAY_SETELEMENT",
            "ARRAY_GETELEMENT",
            "PROPSET",
            "CALLMETHOD",
        },
    }.items():
        operations = {row["op"] for row in functions[name]["instructions"]}

        if not required <= operations:
            raise ValueError(f"Missing instructions in {name}")

    print(
        "Verified inheritance, state, property, comparison, call and array instructions."
    )

    check_phase_e(read(folder, "PhaseECaller"), read(folder, "PhaseEControl"))
    print("Verified Phase E caller and control signatures, call targets and results.")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
