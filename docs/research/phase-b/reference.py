"""Small instruction interpreter for comparing results with the generated module."""

import ctypes
import operator


COMPARISONS = {
    "lt": operator.lt,
    "le": operator.le,
    "gt": operator.gt,
    "ge": operator.ge,
}


def interpret(function, argument):
    frame = {function.parameters[0][0]: argument}
    position = 0

    def value(operand):
        if isinstance(operand, int):
            return operand

        return frame[operand]

    for _ in range(600000):
        operation, *args = function.code[position]

        if operation == "return":
            return value(args[0])

        if operation == "jump":
            position += args[0]
            continue

        if operation == "unless":
            position += 1 if value(args[0]) else args[1]
            continue

        left = value(args[1])

        if operation == "assign":
            result = left
        elif operation == "neg":
            result = -left
        else:
            right = value(args[2])

            if operation == "add":
                result = left + right
            elif operation == "sub":
                result = left - right
            elif operation == "mul":
                result = left * right
            elif operation in COMPARISONS:
                result = COMPARISONS[operation](ctypes.c_int32(left - right).value, 0)
            else:
                raise ValueError(operation)

        frame[args[0]] = ctypes.c_int32(result).value
        position += 1

    raise RuntimeError("reference budget exhausted")
