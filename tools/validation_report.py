"""Rebuild results from the unmodified logs of a single validation session."""

import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

from tools.check_rust_probe import CONFIG, verify
from tools.validation_cases import cases


def results(plugin, papyrus, skse):
    rows = []
    checks = [
        ("A01", skse, "plugin Skyrim-Wasm.dll", "loaded correctly"),
        ("A02", skse, "plugin OpenPapyrus.dll", "loaded correctly"),
        ("A03", plugin, CONFIG, ""),
        ("A04", plugin, "Wasmtime runtime and guest modules initialized.", ""),
        ("A05", plugin, "hooks installed for OpenPapyrus AE 1.1.4.", ""),
        ("A06", plugin, "selected Rust compiler for RustPortProbe.Run.", ""),
    ]
    for key, log, marker, suffix in checks:
        found = [line for line in log.splitlines() if marker in line and suffix in line]
        status = "NOT TESTED"
        if log:
            status = "PASS" if len(found) == 1 else "INCONCLUSIVE"
        rows.append(dict(id=key, expected=marker + suffix, status=status))

    baseline = "NOT TESTED"
    if "SWASM_RUST|" in plugin or "SWASM_RUST|" in papyrus:
        try:
            verify(plugin, papyrus)
            baseline = "PASS"
        except ValueError:
            baseline = "INCONCLUSIVE"

    rows.append(dict(id="B01", expected=[42, 0, 7], status=baseline))
    markers = [
        line.split("B25|", 1)[1].strip()
        for line in papyrus.splitlines()
        if "B25|" in line
    ]
    native = defaultdict(list)
    for line in plugin.splitlines():
        if line.startswith("B25|"):
            fields = line.split("|", 5)
            if len(fields) == 6:
                _, script, method, event, duration, reason = fields
                native[script.lower(), method.lower()].append((event, duration, reason))

    groups = defaultdict(list)
    for key, script, method, _, expected in cases():
        starts = [i for i, line in enumerate(markers) if line == f"START|{key}"]
        prefix = f"VALUE|{key}|"
        values = [i for i, line in enumerate(markers) if line.startswith(prefix)]
        row = dict(id=key, expected=expected, status="NOT TESTED", backend=None)
        rows.append(row)
        if starts or values:
            row["status"] = "INCONCLUSIVE"
            groups[script.lower(), method.lower()].append(row)
            if len(starts) == len(values) == 1 and starts[0] < values[0]:
                row["actual"] = markers[values[0]][len(prefix) :]

    for identity, group in groups.items():
        events = native[identity]
        completed = [item for item in events if item[0] in ("DONE", "VM", "FALLBACK")]
        selected = [item for item in events if item[0] in ("CPP", "RUST")]
        dispatch = [item for item in events if item[0] in ("SYNC", "RESUME")]
        if len(completed) != len(group) or markers.count("BEGIN") != 1:
            continue

        if selected:
            sequence = [item[0] for item in events]
            expected_events = []
            for index, call in enumerate(dispatch):
                expected_events.extend(
                    [selected[0][0] if index == 0 else "HIT", call[0], "DONE"]
                )

            if sequence != expected_events:
                continue

        if not selected and any(
            item[0] not in ("VM", "REJECT", "FALLBACK") for item in events
        ):
            continue

        if any("actual" not in row for row in group):
            continue

        for row, (event, elapsed, _) in zip(group, completed):
            requested = row["id"].split("-")[1]
            if event == "DONE":
                if len(selected) != 1 or len(dispatch) != len(group):
                    continue
                backend = selected[0][0]
                row["execution_ns"] = (
                    int(elapsed) if elapsed.isdecimal() and elapsed != "0" else None
                )
            else:
                backend = "VM"

            row["backend"] = backend
            if event == "FALLBACK" or backend != requested:
                row["status"] = "FALLBACK"
            elif row["actual"] != row["expected"]:
                row["status"] = "FAIL"
            else:
                row["status"] = "PASS"

    state = [line for line in markers if line.startswith("STATE|")]
    status = "NOT TESTED"
    if state:
        status = "PASS" if state == ["STATE|END", "STATE|BEGIN"] else "FAIL"
    rows.append(dict(id="G04", expected="END then BEGIN", actual=state, status=status))

    sequence = [line for line in markers if line.startswith(("START|", "VALUE|"))]
    ordered = []
    for key, *_ in cases():
        ordered.extend([f"START|{key}", f"VALUE|{key}"])

    observed = ["|".join(line.split("|")[:2]) for line in sequence]
    if observed != ordered[: len(observed)] or markers.count("BEGIN") != 1:
        for row in rows:
            if row["status"] == "PASS" and "backend" in row:
                row["status"] = "INCONCLUSIVE"

    for key, scope in [
        ("F04", "Override and invalidate an independent bound object"),
        ("H02", "Cancel and reject stale Rust-owned callbacks in Skyrim"),
        ("I03", "Restore pending Rust SW01 through SKSE"),
        ("J13", "Rust-owned fuel exhaustion and traps in Skyrim"),
    ]:
        rows.append(dict(id=key, expected=scope, status="UNSUPPORTED"))

    for key, scope in [("I01", "Idle save/load"), ("I02", "Post-run save/load")]:
        rows.append(dict(id=key, expected=scope, status="NOT TESTED"))

    return rows


def report(directory):
    def read(name):
        path = directory / name
        if not path.exists():
            return ""
        return path.read_text(encoding="utf-8-sig", errors="replace")

    plugin = read("skyrimwasm.log")
    papyrus = read("Papyrus.0.log")
    rows = results(plugin, papyrus, read("skse64.log"))
    counts = Counter(row["status"] for row in rows)
    payload = dict(
        counts=counts,
        tests=rows,
        native=[line for line in plugin.splitlines() if line.startswith("B25|")],
    )
    lines = [
        "# Batch 2.5 session",
        "",
        f"{len(rows)} checks. " + ", ".join(f"{n} {s}" for s, n in counts.items()),
        "",
        "| ID | Backend | Expected | Observed | Status |",
        "| --- | --- | --- | --- | --- |",
    ]
    for row in rows:
        lines.append(
            f"| {row['id']} | {row.get('backend') or ''} | {row['expected']} "
            f"| {row.get('actual', '')} | {row['status']} |"
        )

    for name, body in [
        ("results.json", json.dumps(payload, indent=2)),
        ("report.md", "\n".join(lines)),
    ]:
        temporary = directory / (name + ".tmp")
        temporary.write_text(body + "\n", encoding="utf-8")
        temporary.replace(directory / name)


if __name__ == "__main__":
    report(Path(sys.argv[1]))
