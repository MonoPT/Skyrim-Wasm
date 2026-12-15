"""Restricted Caprica Skyrim 3.2 reader for the Phase B experiment."""

from dataclasses import dataclass
from io import BytesIO
from pathlib import Path


@dataclass(frozen=True)
class Function:
    name: str
    result: str
    flags: int
    parameters: tuple
    locals: tuple
    code: tuple


# Fixed operand count excludes the tagged count and trailing call arguments.
OPERANDS = {
    1: ("add", 3),
    3: ("sub", 3),
    5: ("mul", 3),
    7: ("div", 3),
    11: ("neg", 2),
    13: ("assign", 2),
    16: ("lt", 3),
    17: ("le", 3),
    18: ("gt", 3),
    19: ("ge", 3),
    20: ("jump", 1),
    22: ("unless", 2),
    23: ("method", 3),
    25: ("static", 3),
    26: ("return", 1),
}


class Reader:
    def __init__(self, data):
        if len(data) > 65536:
            raise ValueError("fixture too large")

        self.stream = BytesIO(data)

    def take(self, count):
        data = self.stream.read(count)

        if len(data) != count:
            raise ValueError("truncated PEX")

        return data

    def integer(self, size=2, signed=False):
        return int.from_bytes(self.take(size), "big", signed=signed)

    def string(self):
        return self.take(self.integer()).decode("utf-8")

    def name(self):
        index = self.integer()

        if index >= len(self.strings):
            raise ValueError("invalid string index")

        return self.strings[index]

    def value(self):
        tag = self.integer(1)

        if tag == 1:
            return self.name()

        if tag == 3:
            return self.integer(4, signed=True)

        raise ValueError(f"unsupported operand tag {tag}")

    def instruction(self):
        opcode = self.integer(1)

        if opcode not in OPERANDS:
            raise ValueError(f"unsupported opcode {opcode}")

        operation, count = OPERANDS[opcode]
        arguments = [self.value() for _ in range(count)]

        if operation in ("method", "static"):
            extra = self.value()

            if not isinstance(extra, int) or not 0 <= extra <= 128:
                raise ValueError("invalid call arity")

            arguments.extend(self.value() for _ in range(extra))

        return (operation, *arguments)

    def declarations(self):
        return tuple((self.name(), self.name()) for _ in range(self.integer()))

    def function(self):
        name = self.name()
        result = self.name()
        self.name()  # Documentation string
        self.take(4)  # User flags
        flags = self.integer(1)

        parameters = self.declarations()
        locals_ = self.declarations()
        code = tuple(self.instruction() for _ in range(self.integer()))

        return Function(name, result, flags, parameters, locals_, code)

    def read(self):
        if self.take(8) != bytes.fromhex("fa 57 c0 de 03 02 00 01"):
            raise ValueError("expected Skyrim 3.2")

        self.take(8)

        for _ in range(3):
            self.string()

        self.strings = [self.string() for _ in range(self.integer())]

        if self.integer(1) or self.integer() or self.integer() != 1:
            raise ValueError("expected no debug data, no user flags and one object")

        owner = self.name()
        # Caprica 0.3.0 writes this length in little-endian order.
        length = int.from_bytes(self.take(4), "little")
        end = self.stream.tell() + length

        if self.name():
            raise ValueError("inheritance excluded")

        self.name()
        self.take(4)

        if self.name() or self.integer() or self.integer():
            raise ValueError("auto state, fields or properties excluded")

        if self.integer() != 1 or self.name():
            raise ValueError("expected one unnamed state")

        functions = [self.function() for _ in range(self.integer())]
        names = {function.name.casefold() for function in functions}

        if len(names) != len(functions):
            raise ValueError("ambiguous function names")

        if self.stream.tell() != end or self.stream.read(1):
            raise ValueError("object length mismatch")

        return owner, functions


def fixture():
    path = Path(__file__).with_name("Probe.hex")

    return bytes.fromhex(path.read_text())
