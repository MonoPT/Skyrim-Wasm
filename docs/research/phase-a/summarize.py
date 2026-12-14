"""Print medians across the three processes per condition."""
import csv
import statistics
import sys
from pathlib import Path

path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("results.csv")
with path.open() as source:
    rows = list(csv.DictReader(source))

for count in ("16", "128", "512", "2048"):
    for pool in ("0", "1"):
        for touch in ("0", "1"):
            for cycle in ("1", "3"):
                sample = [
                    row for row in rows
                    if row["count"] == count and row["pool"] == pool
                    and row["touch"] == touch and row["round"] == cycle
                ]
                assert len(sample) == 3
                print(count, pool, touch, cycle, end=" ")
                for field in list(sample[0])[5:]:
                    values = [float(row[field]) for row in sample]
                    print(round(statistics.median(values), 2), end=" ")
                growth = [int(row["active_kib"]) - int(row["base_kib"]) for row in sample]
                print("RSS delta MiB", round(statistics.median(growth) / 1024, 2))
