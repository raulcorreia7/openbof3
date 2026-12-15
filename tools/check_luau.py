#!/usr/bin/env python3
"""Enforce strict named-type Luau standards via luau-lsp, luau-analyze, stylua, and syntax rules."""

from __future__ import annotations

import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFS_REL = Path("sdk/luau/openbof3.d.luau")
SCAN_DIRS = ("sdk", "games", "mods", "tests")
SKIP_PARTS = ("build", "third_party", ".git")

ANY_RE = re.compile(r"(?:(?::|::|->|\||&|,|<)\s*any\b|\bany\s*(?:\?|\||&|>|\)))")
FUNC_DEF_RE = re.compile(
    r"\bfunction(?:\s+[A-Za-z_][A-Za-z0-9_.:]*)?\s*(?:<[^>]*>)?\s*\("
)
TYPE_ALIAS_LINE_RE = re.compile(r"^\s*(?:export\s+)?type\s+[A-Za-z_][A-Za-z0-9_]*")
DECLARE_LINE_RE = re.compile(
    r"^\s*declare\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*([A-Za-z_][A-Za-z0-9_]*)\s*$"
)
LOCAL_INLINE_TABLE_RE = re.compile(r"\blocal\s+[A-Za-z_][A-Za-z0-9_]*\s*:\s*[^{=\n]*\{")


def resolve_bin(env_var: str, name: str) -> list[str] | None:
    raw = os.environ.get(env_var, "").strip()
    if raw:
        return shlex.split(raw)
    found = shutil.which(name)
    if found:
        return [found]
    local_bin = Path.home() / ".local" / "bin" / name
    if local_bin.is_file():
        return [str(local_bin)]
    return None


def collect_luau_files(root: Path = ROOT) -> list[Path]:
    files: list[Path] = []
    for top in SCAN_DIRS:
        base = root / top
        if not base.exists():
            continue
        for path in sorted(base.rglob("*.luau")):
            if not path.is_file():
                continue
            rel_parts = path.relative_to(root).parts
            if any(part in SKIP_PARTS for part in rel_parts):
                continue
            files.append(path)
    return files


def strip_comments_and_strings(source: str) -> str:
    """Replace comments and string literals with spaces while preserving newlines."""
    out: list[str] = []
    i = 0
    n = len(source)
    while i < n:
        ch = source[i]
        # Long comment --[=[ ... ]=]
        if source.startswith("--[", i):
            eq = 0
            j = i + 3
            while j < n and source[j] == "=":
                eq += 1
                j += 1
            if j < n and source[j] == "[":
                close = "]" + ("=" * eq) + "]"
                end = source.find(close, j + 1)
                stop = n if end == -1 else end + len(close)
                out.extend("\n" if c == "\n" else " " for c in source[i:stop])
                i = stop
                continue
        # Line comment -- ...
        if source.startswith("--", i):
            end = source.find("\n", i)
            stop = n if end == -1 else end
            out.append(" " * (stop - i))
            i = stop
            continue
        # Long string [=[ ... ]=]
        if ch == "[":
            eq = 0
            j = i + 1
            while j < n and source[j] == "=":
                eq += 1
                j += 1
            if j < n and source[j] == "[":
                close = "]" + ("=" * eq) + "]"
                end = source.find(close, j + 1)
                stop = n if end == -1 else end + len(close)
                out.extend("\n" if c == "\n" else " " for c in source[i:stop])
                i = stop
                continue
        # Quoted string
        if ch in ("'", '"'):
            quote = ch
            j = i + 1
            while j < n:
                if source[j] == "\\" and j + 1 < n:
                    j += 2
                    continue
                if source[j] == quote:
                    j += 1
                    break
                j += 1
            out.extend("\n" if c == "\n" else " " for c in source[i:j])
            i = j
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def find_matching_paren(text: str, open_idx: int) -> int:
    depth = 0
    for idx in range(open_idx, len(text)):
        c = text[idx]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return idx
    return -1


def split_top_level(text: str, sep: str = ",") -> list[str]:
    parts: list[str] = []
    depth_p = 0
    depth_b = 0
    depth_a = 0
    start = 0
    for i, ch in enumerate(text):
        if ch == "(":
            depth_p += 1
        elif ch == ")":
            depth_p -= 1
        elif ch == "{":
            depth_b += 1
        elif ch == "}":
            depth_b -= 1
        elif ch == "<":
            depth_a += 1
        elif ch == ">":
            depth_a = max(0, depth_a - 1)
        elif ch == sep and depth_p == 0 and depth_b == 0 and depth_a == 0:
            parts.append(text[start:i])
            start = i + 1
    parts.append(text[start:])
    return parts


def line_no_at(text: str, pos: int) -> int:
    return text.count("\n", 0, pos) + 1


def check_source_rules(rel: str, source: str, is_defs: bool) -> list[str]:
    errors: list[str] = []
    lines = source.splitlines()
    if not lines or lines[0].strip() != "--!strict":
        errors.append(f"{rel}:1: missing '--!strict' directive on line 1")

    cleaned = strip_comments_and_strings(source)

    # Rule 1: Zero 'any' escapes anywhere in type annotations.
    for m in ANY_RE.finditer(cleaned):
        ln = line_no_at(cleaned, m.start())
        errors.append(
            f"{rel}:{ln}: forbidden 'any' type escape; use a named strict type alias"
        )

    # Rule 2: Zero untyped function parameters, missing return types, or inline '{...}' table types in function signatures.
    for m in FUNC_DEF_RE.finditer(cleaned):
        open_idx = m.end() - 1
        close_idx = find_matching_paren(cleaned, open_idx)
        if close_idx == -1:
            continue
        ln = line_no_at(cleaned, m.start())
        params_raw = cleaned[open_idx + 1 : close_idx].strip()
        if params_raw:
            for param in split_top_level(params_raw):
                p = param.strip()
                if not p:
                    continue
                if "{" in p:
                    errors.append(
                        f"{rel}:{ln}: anonymous inline table type in parameter '{p}'; declare a named 'type' alias"
                    )
                if ":" not in p:
                    errors.append(
                        f"{rel}:{ln}: untyped function parameter '{p}'; add an explicit ': Type' annotation"
                    )
        # Check explicit return annotation right after ')'
        after = cleaned[close_idx + 1 :]
        ret_match = re.match(r"\s*:", after)
        if not ret_match:
            errors.append(
                f"{rel}:{ln}: missing explicit return type annotation on function (e.g. ': ()' or ': number')"
            )
        else:
            # Inspect the return type text up to end-of-line for inline '{'
            eol = after.find("\n")
            ret_head = after[ret_match.end() : (len(after) if eol == -1 else eol)]
            if "{" in ret_head:
                errors.append(
                    f"{rel}:{ln}: anonymous inline table type in function return annotation; use a named 'type' alias"
                )

    # Rule 3: Zero anonymous inline '{...}' table types in variable annotations (`local x: { ... } = ...`)
    # or inside function-type signatures (`(arg: { ... }) -> ...` or `-> { ... }`).
    for idx, line in enumerate(cleaned.splitlines(), start=1):
        if LOCAL_INLINE_TABLE_RE.search(line):
            errors.append(
                f"{rel}:{idx}: anonymous inline table type in local annotation; declare a named 'type' alias"
            )
        if "->" in line:
            # In a function type line, any '{' inside parameter parens or after '->' is an inline anonymous table type.
            arrow_idx = line.find("->")
            lhs = line[:arrow_idx]
            rhs = line[arrow_idx + 2 :]
            if "{" in lhs and not TYPE_ALIAS_LINE_RE.match(lhs):
                errors.append(
                    f"{rel}:{idx}: anonymous inline table type in function signature parameter; use a named 'type' alias"
                )
            if "{" in rhs:
                errors.append(
                    f"{rel}:{idx}: anonymous inline table type in function signature return; use a named 'type' alias"
                )
        if is_defs and line.strip().startswith("declare ") and "{" in line:
            errors.append(
                f"{rel}:{idx}: anonymous inline table type in ambient 'declare'; use a named 'export type' alias"
            )

    return errors


def run_self_test() -> int:
    cases: list[tuple[str, str, bool]] = [
        ("missing_strict.luau", "local x: number = 1\n", False),
        ("any_escape.luau", "--!strict\nlocal x: any = 1\n", False),
        (
            "untyped_param.luau",
            "--!strict\nlocal function f(x): number\n    return 1\nend\n",
            False,
        ),
        (
            "missing_return.luau",
            "--!strict\nlocal function f(x: number)\n    return x\nend\n",
            False,
        ),
        (
            "inline_param_table.luau",
            "--!strict\nlocal function f(cfg: { x: number }): number\n    return cfg.x\nend\n",
            False,
        ),
        (
            "inline_sig_table.d.luau",
            "--!strict\nexport type Api = {\n    call: (arg: { x: number }) -> { y: number },\n}\n",
            True,
        ),
        (
            "inline_local_table.luau",
            "--!strict\nlocal cfg: { x: number } = { x = 1 }\n",
            False,
        ),
    ]
    failed = 0
    for name, snippet, is_defs in cases:
        errs = check_source_rules(name, snippet, is_defs)
        if not errs:
            failed += 1
            print(
                f"check_luau.py: self-test FAILED — rule did not fire on {name}",
                file=sys.stderr,
            )
    if failed == 0:
        print(
            f"check_luau.py: strict-Luau self-test passed ({len(cases)}/{len(cases)} rules fired)"
        )
    return 1 if failed > 0 else 0


def build_analyze_prelude(defs_text: str) -> str:
    """Convert ambient .d.luau `export type` + `declare` statements into a valid Luau prelude for luau-analyze."""
    prelude_lines: list[str] = ["--!strict"]
    for line in defs_text.splitlines():
        if line.strip() == "--!strict":
            continue
        m = DECLARE_LINE_RE.match(line)
        if m:
            prelude_lines.append(f"local {m.group(1)}: {m.group(2)} = (nil :: never)")
        else:
            prelude_lines.append(re.sub(r"^export\s+type\b", "type", line))
    return "\n".join(prelude_lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Enforce strict named typing, luau-lsp analyze, luau-analyze, and stylua across all .luau files."
    )
    parser.add_argument(
        "--self-test", action="store_true", help="Run only the negative self-test."
    )
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    rc = run_self_test()

    luau_files = collect_luau_files()
    defs_path = ROOT / DEFS_REL
    if not defs_path.is_file():
        print(f"check_luau.py: missing definitions file {DEFS_REL}", file=sys.stderr)
        return 1

    runtime_scripts = [p for p in luau_files if not p.name.endswith(".d.luau")]

    # 1. Python strict-Luau syntax/typing rules across ALL .luau files (including .d.luau)
    rule_errors: list[str] = []
    for path in luau_files:
        rel = path.relative_to(ROOT).as_posix()
        text = path.read_text(encoding="utf-8")
        rule_errors.extend(
            check_source_rules(rel, text, is_defs=path.name.endswith(".d.luau"))
        )
    if rule_errors:
        for err in rule_errors:
            print(err, file=sys.stderr)
        rc = 1
    else:
        print(
            f"check_luau.py: strict-Luau syntax/type rules clean ({len(luau_files)} files)"
        )

    # 2. luau-lsp analyze --platform=standard --defs=sdk/luau/openbof3.d.luau
    luau_lsp = resolve_bin("LUAU_LSP", "luau-lsp")
    if not luau_lsp:
        print(
            "check_luau.py: luau-lsp not found on PATH or ~/.local/bin",
            file=sys.stderr,
        )
        rc = 1
    elif runtime_scripts:
        cmd = (
            luau_lsp
            + [
                "analyze",
                "--platform=standard",
                f"--defs={defs_path}",
            ]
            + [str(p.relative_to(ROOT)) for p in runtime_scripts]
        )
        proc = subprocess.run(
            cmd, cwd=ROOT, capture_output=True, text=True, check=False
        )
        if proc.returncode != 0:
            print(
                f"check_luau.py: luau-lsp analyze FAILED:\n{proc.stdout}\n{proc.stderr}",
                file=sys.stderr,
            )
            rc = 1
        else:
            print(
                f"check_luau.py: luau-lsp analyze clean ({len(runtime_scripts)} scripts)"
            )

    # 3. luau-analyze --mode=strict with generated ambient prelude from openbof3.d.luau
    luau_analyze = resolve_bin("LUAU_ANALYZE", "luau-analyze")
    if not luau_analyze:
        print(
            "check_luau.py: luau-analyze not found on PATH or ~/.local/bin",
            file=sys.stderr,
        )
        rc = 1
    elif runtime_scripts:
        prelude = build_analyze_prelude(defs_path.read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory(prefix="openbof3_luau_analyze_") as tmp:
            tmp_root = Path(tmp)
            shadow_files: list[str] = []
            for script in runtime_scripts:
                rel = script.relative_to(ROOT)
                dst = tmp_root / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                body_lines = script.read_text(encoding="utf-8").splitlines()
                if body_lines and body_lines[0].strip() == "--!strict":
                    body_lines = body_lines[1:]
                dst.write_text(prelude + "\n".join(body_lines) + "\n", encoding="utf-8")
                shadow_files.append(str(dst))
            proc = subprocess.run(
                luau_analyze + ["--mode=strict"] + shadow_files,
                cwd=ROOT,
                capture_output=True,
                text=True,
                check=False,
            )
            if proc.returncode != 0:
                print(
                    f"check_luau.py: luau-analyze FAILED:\n{proc.stdout}\n{proc.stderr}",
                    file=sys.stderr,
                )
                rc = 1
            else:
                print(
                    f"check_luau.py: luau-analyze --mode=strict clean ({len(runtime_scripts)} scripts)"
                )

    # 4. stylua --check on all runtime .luau scripts
    stylua = resolve_bin("STYLUA", "stylua")
    if not stylua:
        print(
            "check_luau.py: stylua not found on PATH or ~/.local/bin", file=sys.stderr
        )
        rc = 1
    elif runtime_scripts:
        proc = subprocess.run(
            stylua
            + ["--check", "--config-path", str(ROOT / "stylua.toml")]
            + [str(p.relative_to(ROOT)) for p in runtime_scripts],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            print(
                f"check_luau.py: stylua --check FAILED:\n{proc.stdout}\n{proc.stderr}",
                file=sys.stderr,
            )
            rc = 1
        else:
            print(
                f"check_luau.py: stylua --check clean ({len(runtime_scripts)} scripts)"
            )

    return 0 if rc == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
