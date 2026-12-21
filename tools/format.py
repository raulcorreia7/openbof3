#!/usr/bin/env python3
"""Format or check formatting for OpenBOF3 C/C++, Markdown/TOML/JSON, and Python files."""

from __future__ import annotations

import argparse
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CPP_DIRS = ("engine", "sdk", "games", "benchmarks", "tests/properties")
CPP_EXTS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".inl"}
SKIP_SUBSTRINGS = (
    "third_party",
    "tests/base/poison",
    "sdk/content/",
    "engine/foundation/include/foundation/base/",
    "engine/foundation/include/foundation/io/",
    "engine/foundation/include/foundation/host/",
    "engine/foundation/src/io/",
    "engine/foundation/src/host/",
    "engine/foundation/tests/",
)


def collect_cpp_files() -> list[Path]:
    files: list[Path] = []
    for top in CPP_DIRS:
        base = ROOT / top
        if not base.exists():
            continue
        for path in sorted(base.rglob("*")):
            if not path.is_file() or path.suffix not in CPP_EXTS:
                continue
            rel = path.relative_to(ROOT).as_posix()
            if any(part in rel for part in SKIP_SUBSTRINGS):
                continue
            files.append(path)
    return files


def collect_python_files() -> list[Path]:
    return sorted(
        path
        for top in ("tools", *CPP_DIRS)
        for path in (ROOT / top).rglob("*.py")
        if path.is_file()
        and not {"third_party", "build", ".cache"}.intersection(
            path.relative_to(ROOT).parts
        )
    )


def resolve_tool(env_var: str, default_cmd: str) -> list[str]:
    raw = os.environ.get(env_var, "").strip()
    if raw:
        return shlex.split(raw)
    return shlex.split(default_cmd)


def run_cmd(cmd: list[str]) -> int:
    proc = subprocess.run(cmd, cwd=ROOT, check=False)
    return proc.returncode


def main() -> int:
    parser = argparse.ArgumentParser(
        description="OpenBOF3 code formatter and format checker."
    )
    parser.add_argument(
        "--check", action="store_true", help="Check formatting without modifying files."
    )
    args = parser.parse_args()

    rc = 0

    # 1. C/C++ clang-format
    cpp_files = collect_cpp_files()
    if cpp_files:
        cf_default = "clang-format"
        cf_cmd = resolve_tool("CLANG_FORMAT", cf_default)
        cf_flags = ["--dry-run", "--Werror"] if args.check else ["-i"]
        rc |= run_cmd(cf_cmd + cf_flags + [str(p.relative_to(ROOT)) for p in cpp_files])

    # 2. Markdown / TOML / JSON via dprint
    dprint_cmd = resolve_tool("DPRINT", "dprint")
    if shutil.which(dprint_cmd[0]):
        rc |= run_cmd(dprint_cmd + (["check"] if args.check else ["fmt"]))
    else:
        print("format.py: warning: dprint not found on PATH", file=sys.stderr)
        rc |= 1

    # 3. Python scripts via ruff
    py_files = collect_python_files()
    if py_files:
        ruff_default = shutil.which("ruff") or str(Path.home() / ".local/bin/ruff")
        ruff_cmd = resolve_tool("RUFF", ruff_default)
        if shutil.which(ruff_cmd[0]) or Path(ruff_cmd[0]).exists():
            ruff_args = ["format", "--check"] if args.check else ["format"]
            rc |= run_cmd(
                ruff_cmd + ruff_args + [str(p.relative_to(ROOT)) for p in py_files]
            )
        else:
            print(
                "format.py: warning: ruff not found on PATH or ~/.local/bin",
                file=sys.stderr,
            )
            rc |= 1

    # 4. Luau runtime scripts via stylua
    luau_files: list[Path] = []
    for top in ("sdk", "games", "mods", "tests"):
        base = ROOT / top
        if not base.exists():
            continue
        for path in sorted(base.rglob("*.luau")):
            if not path.is_file() or path.name.endswith(".d.luau"):
                continue
            rel = path.relative_to(ROOT).as_posix()
            if "third_party" in rel or "build/" in rel:
                continue
            luau_files.append(path)
    if luau_files:
        stylua_default = shutil.which("stylua") or str(
            Path.home() / ".local/bin/stylua"
        )
        stylua_cmd = resolve_tool("STYLUA", stylua_default)
        if shutil.which(stylua_cmd[0]) or Path(stylua_cmd[0]).exists():
            stylua_args = ["--config-path", str(ROOT / "stylua.toml")]
            if args.check:
                stylua_args.append("--check")
            rc |= run_cmd(
                stylua_cmd
                + stylua_args
                + [str(p.relative_to(ROOT)) for p in luau_files]
            )
        else:
            print(
                "format.py: warning: stylua not found on PATH or ~/.local/bin",
                file=sys.stderr,
            )
            rc |= 1

    return 0 if rc == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
