#!/usr/bin/env python3
"""Run ast-grep rules, docs link check, ruff check, and clang-tidy for OpenBOF3."""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

if __package__:
    from .format import collect_python_files, resolve_tool
else:
    from format import collect_python_files, resolve_tool

ROOT = Path(__file__).resolve().parent.parent
LINT_PREFIXES = (
    "engine/foundation/src/archive/",
    "engine/core/",
    "engine/sim/",
    "engine/rhi/",
    "engine/slang/",
    "engine/client/",
    "engine/hosts/",
    "sdk/pack/",
    "games/",
    "benchmarks/",
    "tests/properties/",
)


def resolve_ast_grep() -> str | None:
    return shutil.which("ast-grep") or shutil.which("sg")


def run_ast_grep_self_test() -> int:
    sg_bin = resolve_ast_grep()
    if not sg_bin:
        print("lint.py: ast-grep/sg not found on PATH", file=sys.stderr)
        return 1

    cases: list[tuple[str, str, str]] = [
        (
            "rules/ast-grep/no-std-any.yml",
            "engine/core/src/sample.cpp",
            "void f() { std::any x; }\n",
        ),
        (
            "rules/ast-grep/hot-path-dense-maps.yml",
            "engine/core/src/sample.cpp",
            "std::unordered_map<int, int> m;\n",
        ),
        (
            "rules/ast-grep/no-version-suffix-api.yml",
            "sdk/include/sample.hpp",
            "struct EngineApiV1 { int x; };\n",
        ),
        (
            "rules/ast-grep/no-retail-caps-in-game-cpp.yml",
            "games/bof3/src/sample.cpp",
            "std::array<int, 3> party; int cap = 999;\n",
        ),
        (
            "rules/ast-grep/no-platform-calls.yml",
            "engine/sim/src/sample.cpp",
            "void f() { ::SDL_GetTicks(); }\n",
        ),
        (
            "rules/ast-grep/no-platform-calls.yml",
            "games/sample/src/game.cpp",
            "void f() { dlopen(path, mode); }\n",
        ),
    ]
    failed = 0
    with tempfile.TemporaryDirectory(prefix="openbof3_sg_selftest_") as tmp_dir:
        tmp_root = Path(tmp_dir)
        for rule_rel, sample_rel, snippet in cases:
            rule_path = ROOT / rule_rel
            sample = tmp_root / sample_rel
            sample.parent.mkdir(parents=True, exist_ok=True)
            sample.write_text(snippet, encoding="utf-8")
            proc = subprocess.run(
                [sg_bin, "scan", "--rule", str(rule_path), sample_rel],
                cwd=tmp_root,
                capture_output=True,
                text=True,
                check=False,
            )
            if proc.returncode == 0:
                failed += 1
                print(
                    f"lint.py: ast-grep self-test FAILED — rule {rule_rel} did not fire on violating snippet",
                    file=sys.stderr,
                )
    if failed == 0:
        print(
            f"lint.py: ast-grep self-test passed ({len(cases)}/{len(cases)} rules fired on synthetic violations)"
        )
    return 1 if failed > 0 else 0


def run_ast_grep_scan() -> int:
    sg_bin = resolve_ast_grep()
    if not sg_bin:
        print("lint.py: ast-grep/sg not found on PATH", file=sys.stderr)
        return 1
    proc = subprocess.run(
        [sg_bin, "scan", "--config", str(ROOT / "sgconfig.yml")], cwd=ROOT, check=False
    )
    if proc.returncode == 0:
        rule_count = len(list((ROOT / "rules" / "ast-grep").glob("*.yml")))
        print(f"lint.py: ast-grep scan clean ({rule_count} rules)")
    return proc.returncode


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
        description="OpenBOF3 static analyzer (ast-grep + docs + ruff + clang-tidy)."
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
    parser.add_argument(
        "--self-test",
        action="store_true",
        help="Run only the ast-grep negative self-test and exit.",
    )
    args = parser.parse_args()

    if args.self_test:
        return run_ast_grep_self_test()

    rc = 0

    # 1. Python ruff check across repository scripts
    py_files = collect_python_files()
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

    # 2. ast-grep structural rules + negative self-test
    if run_ast_grep_self_test() != 0:
        rc = 1
    if run_ast_grep_scan() != 0:
        rc = 1

    # 3. Markdown relative link & stale path verification
    docs_proc = subprocess.run(
        [sys.executable, str(ROOT / "tools" / "check_docs.py")], cwd=ROOT, check=False
    )
    if docs_proc.returncode != 0:
        rc = 1

    # 3b. Strict Luau type-checking, stylua, and named-type enforcement
    luau_proc = subprocess.run(
        [sys.executable, str(ROOT / "tools" / "check_luau.py")], cwd=ROOT, check=False
    )
    if luau_proc.returncode != 0:
        rc = 1

    # 4. C++23 clang-tidy across all OpenBOF3 TUs
    build_dir = (ROOT / args.build_dir).resolve()
    tus = load_target_tus(build_dir)
    if not tus:
        print(
            "lint.py: no OpenBOF3 TUs found in compile_commands.json", file=sys.stderr
        )
        return 1

    db_dir = prepare_filtered_compile_db(build_dir)
    ct_default = "clang-tidy"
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
