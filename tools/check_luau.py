#!/usr/bin/env python3
"""Run the native Luau verification toolchain (luau-lsp, luau-analyze, selene, stylua) and named-type checks."""

from __future__ import annotations

import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFS_REL = Path("sdk/luau/openbof.d.luau")
GAME_DEFS_REL = Path("games/bof3/luau/bof3.d.luau")
SCAN_DIRS = ("sdk", "games", "mods", "tests")
SKIP_PARTS = ("build", "third_party", ".git")

ANY_RE = re.compile(r"(?:(?::|::|->|\||&|,|<)\s*any\b|\bany\s*(?:\?|\||&|>|\)))")
DECLARE_RE = re.compile(
    r"^\s*declare\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*([A-Za-z_][A-Za-z0-9_]*)\s*$"
)
INLINE_SIG_RE = re.compile(
    r"(?:\bfunction\b[^(\n]*\([^)\n]*\{|\blocal\s+[A-Za-z_][A-Za-z0-9_]*\s*:\s*[^{=\n]*\{|->[^{\n]*\{)"
)


def resolve_bin(env_var: str, name: str) -> list[str] | None:
    """Resolve a native Luau tool from env override, PATH, or ~/.local/bin."""
    raw = os.environ.get(env_var, "").strip()
    if raw:
        return shlex.split(raw)
    found = shutil.which(name)
    if found:
        return [found]
    local = Path.home() / ".local" / "bin" / name
    return [str(local)] if local.is_file() else None


def collect_luau_files() -> list[Path]:
    """Collect project-owned .luau files, excluding generated build and third-party trees."""
    files: list[Path] = []
    for top in SCAN_DIRS:
        base = ROOT / top
        if not base.exists():
            continue
        for path in sorted(base.rglob("*.luau")):
            if path.is_file() and not any(
                p in SKIP_PARTS for p in path.relative_to(ROOT).parts
            ):
                files.append(path)
    return files


def check_strict_conventions(path: Path) -> list[str]:
    """Enforce project strict-mode conventions not covered by native static analyzers."""
    rel = path.relative_to(ROOT).as_posix()
    lines = path.read_text(encoding="utf-8").splitlines()
    errors: list[str] = []
    if not lines or lines[0].strip() != "--!strict":
        errors.append(f"{rel}:1: missing '--!strict' on line 1")
    for idx, line in enumerate(lines, start=1):
        code = line.split("--", 1)[0]
        if ANY_RE.search(code):
            errors.append(
                f"{rel}:{idx}: forbidden 'any' escape; use a named type alias"
            )
        if INLINE_SIG_RE.search(code):
            errors.append(
                f"{rel}:{idx}: inline table type in annotation; use a named type alias"
            )
    return errors


def build_analyze_prelude(defs_text: str) -> str:
    """Translate ambient .d.luau declarations into a strict Luau prelude for luau-analyze."""
    out = ["--!strict"]
    for line in defs_text.splitlines():
        if line.strip() == "--!strict":
            continue
        match = DECLARE_RE.match(line)
        if match:
            out.append(f"local {match.group(1)}: {match.group(2)} = (nil :: never)")
        else:
            out.append(re.sub(r"^export\s+type\b", "type", line))
    return "\n".join(out) + "\n"


def run_tool(label: str, cmd: list[str]) -> bool:
    """Execute one native tool and surface its diagnostics on failure."""
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        print(
            f"check_luau.py: {label} FAILED:\n{proc.stdout}\n{proc.stderr}",
            file=sys.stderr,
        )
        return False
    print(f"check_luau.py: {label} clean")
    return True


def _run_luau_lsp(defs_paths: list[Path], rel_runtime: list[str]) -> bool:
    luau_lsp = resolve_bin("LUAU_LSP", "luau-lsp")
    if not luau_lsp:
        print("check_luau.py: luau-lsp not found", file=sys.stderr)
        return False
    defs_args = [f"--defs={path}" for path in defs_paths]
    return run_tool(
        f"luau-lsp analyze ({len(rel_runtime)} scripts)",
        luau_lsp + ["analyze", "--platform=standard"] + defs_args + rel_runtime,
    )


def _run_luau_analyze(defs_paths: list[Path], runtime: list[Path]) -> bool:
    luau_analyze = resolve_bin("LUAU_ANALYZE", "luau-analyze")
    if not luau_analyze:
        print("check_luau.py: luau-analyze not found", file=sys.stderr)
        return False
    combined_defs = "\n".join(p.read_text(encoding="utf-8") for p in defs_paths)
    prelude = build_analyze_prelude(combined_defs)
    with tempfile.TemporaryDirectory(prefix="openbof3_luau_") as tmp:
        tmp_root = Path(tmp)
        shadow: list[str] = []
        for script in runtime:
            dst = tmp_root / script.relative_to(ROOT)
            dst.parent.mkdir(parents=True, exist_ok=True)
            body = script.read_text(encoding="utf-8").splitlines()
            if body and body[0].strip() == "--!strict":
                body = body[1:]
            dst.write_text(prelude + "\n".join(body) + "\n", encoding="utf-8")
            shadow.append(str(dst))
        return run_tool(
            f"luau-analyze --mode=strict ({len(runtime)} scripts)",
            luau_analyze + ["--mode=strict"] + shadow,
        )


def _run_selene(rel_runtime: list[str]) -> bool:
    selene = resolve_bin("SELENE", "selene")
    if not selene:
        print("check_luau.py: selene not found", file=sys.stderr)
        return False
    return run_tool(f"selene ({len(rel_runtime)} scripts)", selene + rel_runtime)


def _run_stylua(rel_runtime: list[str]) -> bool:
    stylua = resolve_bin("STYLUA", "stylua")
    if not stylua:
        print("check_luau.py: stylua not found", file=sys.stderr)
        return False
    return run_tool(
        f"stylua --check ({len(rel_runtime)} scripts)",
        stylua + ["--check", "--config-path", str(ROOT / "stylua.toml")] + rel_runtime,
    )


def main() -> int:
    luau_files = collect_luau_files()
    defs_path = ROOT / DEFS_REL
    if not defs_path.is_file():
        print(f"check_luau.py: missing {DEFS_REL}", file=sys.stderr)
        return 1

    runtime = [p for p in luau_files if not p.name.endswith(".d.luau")]
    rel_runtime = [str(p.relative_to(ROOT)) for p in runtime]
    conv_errors = [err for path in luau_files for err in check_strict_conventions(path)]
    if conv_errors:
        for err in conv_errors:
            print(err, file=sys.stderr)
        ok = False
    else:
        print(f"check_luau.py: strict conventions clean ({len(luau_files)} files)")
        ok = True

    if not runtime:
        return 0 if ok else 1

    defs_paths = [defs_path]
    game_defs = ROOT / GAME_DEFS_REL
    if game_defs.is_file():
        defs_paths.append(game_defs)

    ok &= _run_luau_lsp(defs_paths, rel_runtime)
    ok &= _run_luau_analyze(defs_paths, runtime)
    ok &= _run_selene(rel_runtime)
    ok &= _run_stylua(rel_runtime)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
