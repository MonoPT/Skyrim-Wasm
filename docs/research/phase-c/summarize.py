import csv
from collections import defaultdict
from statistics import median
import sys


for filename in sys.argv[1:]:
    samples = defaultdict(list)

    with open(filename) as stream:
        for row in csv.DictReader(stream):
            key = row["guest"], int(row["count"]), row["method"]
            samples[key].append(float(row["ns_per_call"]))

    assert len(samples) == 40
    assert all(len(values) == 11 for values in samples.values())

    print(filename, "median ns per call, scalar / batch")

    for guest in sorted({key[0] for key in samples}):
        pairs = []

        for count in [1, 4, 16, 64, 256]:
            scalar = median(samples[guest, count, "scalar"])
            batch = median(samples[guest, count, "batch"])

            pairs.append(f"{scalar:.1f}/{batch:.1f}")

        print(guest, *pairs)
