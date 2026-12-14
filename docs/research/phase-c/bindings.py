"""Generate declarations for the fixed i32 research contract."""

import json
from pathlib import Path
import sys


def generate(destination):
    contract = json.loads(Path("contract.json").read_text())
    namespace = contract["namespace"]

    cpp = []
    rust = [f'#[link(wasm_import_module = "{namespace}")]', 'extern "C" {']
    typescript = []

    for name, parameters in contract["imports"].items():
        c_args = ", ".join(f"int {item}" for item in parameters)
        typed = ", ".join(f"{item}: i32" for item in parameters)

        cpp.extend([
            f'extern "C" __attribute__((import_module("{namespace}"), import_name("{name}")))',
            f'int {name}({c_args});',
            "",
        ])

        rust.append(f"    fn {name}({typed}) -> i32;")

        typescript.extend([
            f'@external("{namespace}", "{name}")',
            f"export declare function {name}({typed}): i32;",
            "",
        ])

    rust.append("}")

    for file, lines in [("api.h", cpp), ("api.rs", rust), ("api.ts", typescript)]:
        text = "\n".join(lines).rstrip() + "\n"
        (destination / file).write_text(text)


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
