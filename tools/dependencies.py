"""Verify downloaded WABT archive before installing developer tools."""

import hashlib
from pathlib import Path
import platform
import shutil
import sys
import tarfile
import tempfile
import urllib.request


ROOT = Path(".tools")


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


def copy_file(source, path):
    with source:
        data = source.read()

    if path.exists() and path.read_bytes() == data:
        return

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def install_disassembler(target):
    if platform.machine().lower() not in ("amd64", "x86_64"):
        raise ValueError("These developer binaries require x86-64")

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
    if "--cross" not in sys.argv:
        install_disassembler(target)
