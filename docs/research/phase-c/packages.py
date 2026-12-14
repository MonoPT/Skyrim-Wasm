"""Offline resolution experiment using local, trusted fixtures."""

import hashlib
import json
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory

import wasmtime

from host import CONTRACT, validate


def inspect_package(engine, directory, grants):
    manifest = json.loads((directory / "manifest.json").read_text())
    name = manifest["id"]

    if not re.fullmatch(r"[a-z][a-z0-9_]*", name) or directory.name != name:
        raise ValueError("invalid identity")

    if manifest["abi"] != CONTRACT["namespace"]:
        raise ValueError("unsupported ABI")

    requested = set(manifest["requires"])

    if not requested <= grants.get(name, set()):
        raise ValueError("denied capability")

    binary = (directory / "main.wasm").read_bytes()

    if hashlib.sha256(binary).hexdigest() != manifest["sha256"]:
        raise ValueError("digest mismatch")

    validate(wasmtime.Module(engine, binary), requested)

    return manifest


def resolve(packages):
    available = {}

    for package in packages:
        name = package["id"]

        if name in available:
            raise ValueError("duplicate identity")

        available[name] = package

    active = set()
    order = []

    def visit(name):
        if name in active:
            raise ValueError("dependency cycle")

        if name in order:
            return

        active.add(name)

        for dependency, version in sorted(available[name]["dependencies"].items()):
            if dependency not in available:
                raise ValueError("missing dependency")

            if available[dependency]["version"] != version:
                raise ValueError("version conflict")

            visit(dependency)

        active.remove(name)
        order.append(name)

    for name in sorted(available):
        visit(name)

    return order


def rejected(reason, operation, *arguments):
    try:
        operation(*arguments)
    except ValueError as error:
        assert str(error) == reason, error

        return

    raise AssertionError(reason)


def exercise(root, folder):
    engine = wasmtime.Engine()
    capabilities = set(CONTRACT["imports"])
    grants = {"base": capabilities, "addon": capabilities}

    def stage(name, guest, dependencies):
        directory = root / name
        directory.mkdir(parents=True)

        binary = (folder / f"{guest}.wasm").read_bytes()
        manifest = {
            "id": name,
            "version": "1.0.0",
            "abi": CONTRACT["namespace"],
            "sha256": hashlib.sha256(binary).hexdigest(),
            "requires": sorted(capabilities),
            "dependencies": dependencies,
        }

        (directory / "main.wasm").write_bytes(binary)
        (directory / "manifest.json").write_text(json.dumps(manifest, indent=4))

        return inspect_package(engine, directory, grants)

    base = stage("base", "rust", {})
    addon = stage("addon", "cpp", {"base": "1.0.0"})

    assert resolve([addon, base]) == resolve([base, addon]) == ["base", "addon"]

    rejected("duplicate identity", resolve, [base, base])
    rejected("missing dependency", resolve, [addon])
    rejected("version conflict", resolve, [base | {"version": "2.0.0"}, addon])

    circular = base | {"dependencies": {"addon": "1.0.0"}}
    rejected("dependency cycle", resolve, [circular, addon])

    directory = root / "base"
    rejected("denied capability", inspect_package, engine, directory, {})

    def check_change(reason, **change):
        (directory / "manifest.json").write_text(json.dumps(base | change))

        rejected(reason, inspect_package, engine, directory, grants)

    check_change("invalid identity", id="../base")
    check_change("unsupported ABI", abi="probe_v2")
    check_change("digest mismatch", sha256="0" * 64)
    check_change("denied capability", requires=["file"])
    check_change("missing grant or duplicate import", requires=["read"])

    wrong_type = '(module (import "probe_v1" "read" (func (param i64) (result i32))))'
    binary = wasmtime.wat2wasm(wrong_type)
    (directory / "main.wasm").write_bytes(binary)

    check_change("wrong import signature", sha256=hashlib.sha256(binary).hexdigest())


with TemporaryDirectory() as temporary:
    exercise(Path(temporary) / "Data" / "SkyrimWasm", Path(sys.argv[1]))

print("Package order and eleven rejection cases passed.")
