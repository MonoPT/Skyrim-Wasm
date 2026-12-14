"""Report medians in nanoseconds and WASM ranges for one run."""

import csv
from pathlib import Path
from statistics import median
import sys


def read(name):
    with (Path(sys.argv[1]) / name).open() as source:
        return list(csv.DictReader(source))


def values(rows, field, limit):
    samples = [float(row[field]) for row in rows if int(row["limit"]) == limit]

    assert len(samples) == 11

    return samples


timings = read("timing.csv")
callbacks = read("boundary.csv")
preparation = read("preparation.csv")

for key in ("decode_ns", "lower_ns", "compile_ns", "instantiate_ns"):
    series = [int(row[key]) for row in preparation]

    print(key, "first", series[0], "remaining median", median(series[1:]))

print("limit, interpreter, wasm, wasm min, wasm max, callback loop")

for limit in sorted({int(row["limit"]) for row in timings}):
    host = values(timings, "interpreter_ns", limit)
    guest = values(timings, "wasm_ns", limit)
    callback = values(callbacks, "host_loop_ns", limit)

    print(limit, median(host), median(guest), min(guest), max(guest), median(callback))
