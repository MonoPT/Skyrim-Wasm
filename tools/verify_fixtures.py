"""Check compiler output for the R24 and R25 probes without executing it."""

from pathlib import Path
import sys

from pex_info import Inspector


def read(folder, name):
    scripts = Inspector((folder / f"{name}.pex").read_bytes()).read()

    if len(scripts) != 1 or scripts[0]["name"] != name:
        raise ValueError(f"Expected one object named {name}")

    return scripts[0]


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


if __name__ == "__main__":
    check(Path(sys.argv[1]))
