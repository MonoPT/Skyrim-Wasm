"""Select pure scalar functions and lower a single structured loop to Wasm."""

import wasmtime as wasm


INTEGER_COMPARISONS = {"lt", "le", "gt", "ge"}


class Ineligible(ValueError):
    pass


def check_loop(code):
    jumps = [i for i, row in enumerate(code) if row[0] == "jump"]
    exits = [i for i, row in enumerate(code) if row[0] == "unless"]

    if not jumps and not exits:
        return None

    if len(jumps) != 1 or len(exits) != 1:
        raise Ineligible("only a single loop is supported")

    back = jumps[0]
    branch = exits[0]
    delta = code[back][1]
    skip = code[branch][2]

    if not isinstance(delta, int) or not isinstance(skip, int):
        raise Ineligible("nonliteral branch")

    header = back + delta

    if not 0 <= header < branch < back or branch + skip != back + 1:
        raise Ineligible("unstructured loop")

    return header


def lower(function):
    if function.flags != 1 or function.result != "Int":
        raise Ineligible("requires a global integer function")

    if len(function.parameters) != 1 or function.parameters[0][1] != "Int":
        raise Ineligible("requires one integer parameter")

    declarations = function.parameters + function.locals
    slots = {}
    types = {}

    for index, (name, kind) in enumerate(declarations):
        if name.casefold() in types or kind not in ("Int", "Bool"):
            raise Ineligible("ambiguous or unsupported slot")

        slots[name] = index
        types[name.casefold()] = kind

    code = function.code

    if not code or len(code) > 256 or code[-1][0] != "return":
        raise Ineligible("expected a bounded body with a final return")

    header = check_loop(code)
    initialized = {function.parameters[0][0]}
    lines = ["(module", '  (func (export "run") (param i32) (result i32)']

    for _ in function.locals:
        lines.append("    (local i32)")

    def read(value, kind="Int"):
        if isinstance(value, int) and kind == "Int":
            lines.append(f"    i32.const {value}")
            return

        if value not in initialized or types[value.casefold()] != kind:
            raise Ineligible("unknown, uninitialized or mistyped read")

        lines.append(f"    local.get {slots[value]}")

    for index, (op, *args) in enumerate(code):
        if index == header:
            lines.extend(["    block $done", "    loop $again"])

        if op == "unless":
            read(args[0], "Bool")
            before_body = initialized.copy()
            lines.extend(["    i32.eqz", "    br_if $done"])
            continue

        if op == "jump":
            # The loop may execute zero times.
            initialized = before_body
            lines.extend(["    br $again", "    end", "    end"])
            continue

        if op == "return":
            if index != len(code) - 1:
                raise Ineligible("early return")

            read(args[0])
            continue

        if (
            op not in ("assign", "add", "sub", "mul", "neg")
            and op not in INTEGER_COMPARISONS
        ):
            raise Ineligible(f"excluded operation {op}")

        destination = args[0]
        kind = "Bool" if op in INTEGER_COMPARISONS else "Int"

        if destination not in slots or types[destination.casefold()] != kind:
            raise Ineligible("nonlocal or mistyped write")

        if op == "neg":
            lines.append("    i32.const 0")
            read(args[1])
            lines.append("    i32.sub")
        else:
            read(args[1])

        if op not in ("assign", "neg"):
            read(args[2])

            if op in INTEGER_COMPARISONS:
                # OpenPapyrus tests the sign of a wrapping difference.
                lines.extend(["    i32.sub", "    i32.const 0", f"    i32.{op}_s"])
            else:
                lines.append(f"    i32.{op}")

        lines.append(f"    local.set {slots[destination]}")
        initialized.add(destination)

    lines.extend(["  )", ")"])

    return bytes(wasm.wat2wasm("\n".join(lines)))


def check_policy(function, allowed, denied, enabled=True):
    name = function.name.casefold()

    if not enabled or name in denied or name not in allowed:
        raise Ineligible("selection policy")
