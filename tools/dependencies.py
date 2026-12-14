"""Verify downloaded Wasmtime and WABT archives before installing developer tools."""

import hashlib
from pathlib import Path
import platform
import shutil
import sys
import tarfile
import tempfile
import urllib.request
import zipfile


VERSION = "48.0.11"
ROOT = Path(".tools")
LOCK = Path("docs/research/phase-d/artifacts.sha256")


def fetch(name, url, expected):
    cache = ROOT / "archives"
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / name

    if not archive.exists():
        with tempfile.TemporaryDirectory(dir=cache) as temporary:
            download = Path(temporary) / name

            with (
                urllib.request.urlopen(url, timeout=90) as response,
                download.open("wb") as target,
            ):
                shutil.copyfileobj(response, target)

            verify(download, expected)
            download.replace(archive)

    verify(archive, expected)

    return archive


def verify(path, expected):
    with path.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()

    if actual != expected:
        raise ValueError(
            f"Checksum mismatch for {path}. Expected {expected}, received {actual}"
        )


def contents_digest(directory):
    digest = hashlib.sha256()

    for path in sorted(directory.rglob("*")):
        if path.is_file():
            digest.update(path.relative_to(directory).as_posix().encode())

            with path.open("rb") as stream:
                digest.update(hashlib.file_digest(stream, "sha256").digest())

    return digest.hexdigest()


def install(target):
    if platform.machine().lower() not in ("amd64", "x86_64"):
        raise ValueError("These research binaries require x86-64")

    suffix = "zip" if target == "windows" else "tar.xz"
    folder = f"wasmtime-v{VERSION}-x86_64-{target}-c-api"
    name = f"{folder}.{suffix}"
    url = f"https://github.com/bytecodealliance/wasmtime/releases/download/v{VERSION}/{name}"

    digests = {
        filename: digest
        for digest, filename in map(str.split, LOCK.read_text().splitlines())
    }
    archive = fetch(name, url, digests[name])
    destination = ROOT / f"wasmtime-{target}"

    stamp = ROOT / f"wasmtime-{target}.sha256"

    if stamp.exists() and stamp.read_text() == digests[name] + contents_digest(
        destination
    ):
        return

    if target == "windows":
        with zipfile.ZipFile(archive) as source:
            libraries = {f"{folder}/lib/wasmtime.dll", f"{folder}/lib/wasmtime.dll.lib"}

            for member in source.namelist():
                if member.endswith("/"):
                    continue

                if member.startswith(f"{folder}/include/") or member in libraries:
                    relative = member.split("/", 1)[1]
                    copy_file(source.open(member), destination / relative)
    else:
        with tarfile.open(archive, "r:xz") as source:
            for member in source:
                if not member.isfile():
                    continue

                if (
                    member.name.startswith(f"{folder}/include/")
                    or member.name == f"{folder}/lib/libwasmtime.so"
                ):
                    copy_file(
                        source.extractfile(member),
                        destination / member.name.split("/", 1)[1],
                    )

    stamp.write_text(digests[name] + contents_digest(destination))


def copy_file(source, path):
    with source:
        data = source.read()

    if path.exists() and path.read_bytes() == data:
        return

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def install_disassembler(target):
    digests = {
        "linux": "1df1254b6639f5f1f89665907ee8cd0cd30114f40483515e583cccb86240840f",
        "windows": "c2215e52d3beff6cc0b6496aaef652399327084b9709ac5ec037b910c311a6c9",
    }

    name = f"wabt-1.0.39-{target}-x64.tar.gz"
    url = f"https://github.com/WebAssembly/wabt/releases/download/1.0.39/{name}"
    archive = fetch(name, url, digests[target])
    binary = "wasm-objdump.exe" if target == "windows" else "wasm-objdump"

    with tarfile.open(archive, "r:gz") as source:
        for member in source:
            if member.isfile() and member.name.endswith("/bin/" + binary):
                path = ROOT / binary
                copy_file(source.extractfile(member), path)
                path.chmod(0o755)
                return

    raise ValueError(f"{binary} missing from archive")


if __name__ == "__main__":
    target = sys.argv[1]
    install(target)

    if "--cross" not in sys.argv:
        install_disassembler(target)
