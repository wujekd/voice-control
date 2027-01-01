"""Collect notices from the exact locked dependency graph used by cargo-c."""
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
registry = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo")) / "registry/src"
packages = subprocess.check_output([
    "cargo", "tree", "--offline", "--locked", "--manifest-path", "libDF/Cargo.toml",
    "--no-default-features", "--features", "capi", "-e", "normal",
    "--prefix", "none", "--format", "{p}|{l}", "--no-dedupe",
], cwd=root / "third_party/DeepFilterNet", text=True)
with Path(sys.argv[1]).open("w") as out:
    for row in sorted(set(packages.splitlines())):
        package, license_id = row.split("|", 1)
        if package.startswith("deep_filter "):
            continue
        name, version = package.split(" (")[0].split(" v", 1)
        source = next(registry.glob(f"*/{name}-{version}"), None)
        if source is None:
            raise RuntimeError(row)
        print(package, license_id, file=out)
        for file in sorted(source.iterdir()):
            if file.is_file() and file.name.upper().startswith(("LICENSE", "LICENCE", "COPYING", "NOTICE", "UNLICENSE")):
                print(file.read_text(errors="replace"), file=out)
        print(file=out)
