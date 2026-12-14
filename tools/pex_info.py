"""Read the Skyrim 3.2 layout without changing the Phase B translator."""

from io import BytesIO
import struct


OPCODES = (
    ("NOP", 0),
    ("IADD", 3),
    ("FADD", 3),
    ("ISUB", 3),
    ("FSUB", 3),
    ("IMUL", 3),
    ("FMUL", 3),
    ("IDIV", 3),
    ("FDIV", 3),
    ("IMOD", 3),
    ("NOT", 2),
    ("INEG", 2),
    ("FNEG", 2),
    ("ASSIGN", 2),
    ("CAST", 2),
    ("CMP_EQ", 3),
    ("CMP_LT", 3),
    ("CMP_LTE", 3),
    ("CMP_GT", 3),
    ("CMP_GTE", 3),
    ("JMP", 1),
    ("JMPT", 2),
    ("JMPF", 2),
    ("CALLMETHOD", 3),
    ("CALLPARENT", 2),
    ("CALLSTATIC", 3),
    ("RETURN", 1),
    ("STRCAT", 3),
    ("PROPGET", 3),
    ("PROPSET", 3),
    ("ARRAY_CREATE", 2),
    ("ARRAY_LENGTH", 2),
    ("ARRAY_GETELEMENT", 3),
    ("ARRAY_SETELEMENT", 3),
    ("ARRAY_FINDELEMENT", 4),
    ("ARRAY_RFINDELEMENT", 4),
)


class Inspector:
    def __init__(self, data):
        if len(data) > 4 * 1024 * 1024:
            raise ValueError("PEX exceeds the 4 MiB inspection limit")

        self.stream = BytesIO(data)
        self.strings = []

    def take(self, size):
        data = self.stream.read(size)

        if len(data) != size:
            raise ValueError("truncated PEX")

        return data

    def number(self, width=2):
        return int.from_bytes(self.take(width), "big")

    def text(self):
        return self.take(self.number()).decode("utf-8")

    def name(self):
        index = self.number()

        if index >= len(self.strings):
            raise ValueError("invalid string index")

        return self.strings[index]

    def value(self):
        tag = self.number(1)

        if tag == 0:
            return None

        if tag == 1:
            return {"identifier": self.name()}

        if tag == 2:
            return self.name()

        if tag == 3:
            return int.from_bytes(self.take(4), "big", signed=True)

        if tag == 4:
            return struct.unpack(">f", self.take(4))[0]

        if tag == 5:
            return bool(self.number(1))

        raise ValueError(f"unknown operand tag {tag}")

    def instruction(self, index, count):
        opcode = self.number(1)

        if opcode >= len(OPCODES):
            raise ValueError(f"unknown Skyrim opcode {opcode}")

        name, arity = OPCODES[opcode]
        operands = [self.value() for _ in range(arity)]
        row = {"index": index, "op": name, "operands": operands}

        if name in ("CALLSTATIC", "CALLMETHOD", "CALLPARENT"):
            extra = self.value()

            if type(extra) is not int or not 0 <= extra <= 128:
                raise ValueError("unexpected call arity")

            operands.extend(self.value() for _ in range(extra))

        if name in ("JMP", "JMPT", "JMPF"):
            offset = operands[-1]

            if type(offset) is not int or not 0 <= index + offset <= count:
                raise ValueError("invalid branch target")

            row["target"] = index + offset

        return row

    def declarations(self):
        return [(self.name(), self.name()) for _ in range(self.number())]

    def function(self, name):
        result = self.name()
        self.name()
        self.take(4)
        flags = self.number(1)
        parameters = self.declarations()
        locals_ = self.declarations()
        count = self.number()

        return {
            "name": name,
            "result": result,
            "global": bool(flags & 1),
            "native": bool(flags & 2),
            "parameters": parameters,
            "locals": locals_,
            "instructions": [self.instruction(i, count) for i in range(count)],
        }

    def field(self):
        name = self.name()
        kind = self.name()
        self.take(4)

        return {"name": name, "type": kind, "default": self.value()}

    def property_info(self):
        item = {"name": self.name(), "type": self.name()}
        self.name()
        self.take(4)
        flags = self.number(1)

        if flags & 4:
            item["backing"] = self.name()
        else:
            if flags & 1:
                item["get"] = self.function("get")

            if flags & 2:
                item["set"] = self.function("set")

        return item

    def state(self):
        name = self.name()
        functions = [self.function(self.name()) for _ in range(self.number())]

        return {"name": name, "functions": functions}

    def script(self):
        name = self.name()
        size = self.take(4)
        start = self.stream.tell()
        parent = self.name()
        self.name()
        self.take(4)

        script = {
            "name": name,
            "parent": parent,
            "auto_state": self.name(),
            "fields": [self.field() for _ in range(self.number())],
            "properties": [self.property_info() for _ in range(self.number())],
            "states": [self.state() for _ in range(self.number())],
        }

        # Caprica 0.3.0 writes this one field in little-endian order.
        consumed = self.stream.tell() - start

        if consumed not in (
            int.from_bytes(size, "little"),
            int.from_bytes(size, "big"),
        ):
            raise ValueError("object length mismatch")

        return script

    def read(self):
        if self.take(8) != bytes.fromhex("fa 57 c0 de 03 02 00 01"):
            raise ValueError("expected Skyrim 3.2 PEX")

        self.take(8)

        for _ in range(3):
            self.take(self.number())

        self.strings = [self.text() for _ in range(self.number())]

        if self.number(1):
            self.take(8)

            for _ in range(self.number()):
                self.take(7)
                self.take(2 * self.number())

        self.take(3 * self.number())
        scripts = [self.script() for _ in range(self.number())]

        if not scripts or self.stream.read(1):
            raise ValueError("empty or trailing PEX data")

        return scripts
