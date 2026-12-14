#!/usr/bin/env python3
"""Run clang-tidy (parallelized over compile_commands.json) and ruff check for OpenBOF3."""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINT_PREFIXES = (
    "engine/core/",
    "engine/sim/",
    "engine/rhi/",
    "engine/slang/",
    "engine/client/",
    "engine/hosts/",
    "sdk/pack/",
    "games/",
    "benchmarks/",
)


def resolve_tool(env_var: str, default_cmd: str) -> list[str]:
    raw = os.environ.get(env_var, "").strip()
    if raw:
        return shlex.split(raw)
    return shlex.split(default_cmd)


def load_target_tus(build_dir: Path) -> list[Path]:
    db_path = build_dir / "compile_commands.json"
    if not db_path.exists():
        raise FileNotFoundError(
            f"missing {db_path}; run `make configure PRESET=linux-debug` first"
        )

    entries = json.loads(db_path.read_text(encoding="utf-8"))
    seen: set[Path] = set()
    targets: list[Path] = []
    for entry in entries:
        src = Path(entry["file"]).resolve()
        if src in seen:
            continue
        try:
            rel = src.relative_to(ROOT).as_posix()
        except ValueError:
            continue
        if rel.startswith(LINT_PREFIXES):
            seen.add(src)
            targets.append(src)
    return sorted(targets)


def prepare_filtered_compile_db(build_dir: Path) -> Path:
    db_path = build_dir / "compile_commands.json"
    entries = json.loads(db_path.read_text(encoding="utf-8"))
    for entry in entries:
        if "command" in entry:
            entry["command"] = entry["command"].replace(" -fno-gnu-unique", "")
        if "arguments" in entry:
            entry["arguments"] = [
                arg for arg in entry["arguments"] if arg != "-fno-gnu-unique"
            ]
    out_dir = build_dir / ".clang-tidy-db"
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "compile_commands.json").write_text(
        json.dumps(entries), encoding="utf-8"
    )
    return out_dir


def run_clang_tidy_tu(
    clang_tidy_cmd: list[str], db_dir: Path, src: Path
) -> tuple[Path, int, str]:
    cmd = clang_tidy_cmd + [f"-p={db_dir}", "--quiet", str(src)]
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, check=False)
    combined = (proc.stdout + "\n" + proc.stderr).strip()
    return src, proc.returncode, combined


def main() -> int:
    parser = argparse.ArgumentParser(
        description="OpenBOF3 static analyzer (clang-tidy + ruff)."
    )
    parser.add_argument(
        "--build-dir",
        default="build/linux-debug",
        help="CMake build dir with compile_commands.json.",
    )
    parser.add_argument(
        "-j",
        "--jobs",
        type=int,
        default=os.cpu_count() or 4,
        help="Parallel worker count.",
    )
    args = parser.parse_args()

    rc = 0

    # 1. Python ruff check on tools/*.py
    py_files = (
        sorted((ROOT / "tools").glob("*.py")) if (ROOT / "tools").exists() else []
    )
    if py_files:
        ruff_default = shutil.which("ruff") or str(Path.home() / ".local/bin/ruff")
        ruff_cmd = resolve_tool("RUFF", ruff_default)
        proc = subprocess.run(
            ruff_cmd + ["check"] + [str(p.relative_to(ROOT)) for p in py_files],
            cwd=ROOT,
            check=False,
        )
        if proc.returncode != 0:
            rc = 1

    # 2. C++23 clang-tidy across all OpenBOF3 TUs
    build_dir = (ROOT / args.build_dir).resolve()
    tus = load_target_tus(build_dir)
    if not tus:
        print(
            "lint.py: no OpenBOF3 TUs found in compile_commands.json", file=sys.stderr
        )
        return 1

    db_dir = prepare_filtered_compile_db(build_dir)
    ct_default = (
        "uvx --quiet clang-tidy==20.1.0" if shutil.which("uvx") else "clang-tidy"
    )
    ct_cmd = resolve_tool("CLANG_TIDY", ct_default)

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = [pool.submit(run_clang_tidy_tu, ct_cmd, db_dir, tu) for tu in tus]
        for fut in concurrent.futures.as_completed(futures):
            src, code, output = fut.result()
            if code != 0:
                failed += 1
                rel = src.relative_to(ROOT).as_posix()
                print(f"=== clang-tidy FAILED: {rel} ===\n{output}\n", file=sys.stderr)

    print(f"lint.py: clang-tidy checked {len(tus)} TUs ({failed} failed)")
    if failed > 0:
        rc = 1

    return rc


if __name__ == "__main__":
    raise SystemExit(main())
