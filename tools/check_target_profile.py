#!/usr/bin/env python3
"""Measure target-profile peak RSS (optional CPU cap) and audit ELF GLIBC versions."""

from __future__ import annotations

import argparse
import os
import re
import resource
import shutil
import subprocess
import sys
from pathlib import Path

GLIBC_VER_RE = re.compile(r"\bGLIBC_(\d+(?:\.\d+)+)\b")
GLIBC_SYM_RE = re.compile(r"\s(\S+@GLIBC_(\d+(?:\.\d+)+))\b")


def parse_ver(text: str) -> tuple[int, ...]:
    return tuple(int(p) for p in text.split("."))


def run_with_peak_rss(
    cmd: list[str], stdin_text: str | None, taskset: str | None
) -> tuple[int, int]:
    if taskset and shutil.which("taskset"):
        cmd = ["taskset", "-c", taskset, *cmd]
    pipe = subprocess.PIPE if stdin_text is not None else subprocess.DEVNULL
    proc = subprocess.Popen(cmd, stdin=pipe, text=True)
    if stdin_text is not None and proc.stdin is not None:
        try:
            proc.stdin.write(stdin_text)
        except BrokenPipeError:
            pass
        finally:
            proc.stdin.close()
    if hasattr(os, "wait4"):
        _, status, rusage = os.wait4(proc.pid, 0)
        rc, kib = os.waitstatus_to_exitcode(status), int(rusage.ru_maxrss)
    else:
        rc = proc.wait()
        kib = int(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss)
    return rc, kib // 1024 if sys.platform == "darwin" else kib


def collect_elfs(dirs: list[Path]) -> list[Path]:
    seen: set[Path] = set()
    for directory in dirs:
        if not directory.is_dir():
            continue
        for entry in sorted(directory.iterdir()):
            resolved = entry.resolve() if entry.is_file() else None
            if not resolved or resolved in seen:
                continue
            try:
                with resolved.open("rb") as fh:
                    if fh.read(4) == b"\x7fELF":
                        seen.add(resolved)
            except OSError:
                continue
    return sorted(seen)


def audit_glibc(dirs: list[Path], max_glibc: str) -> tuple[str | None, list[str]]:
    readelf = shutil.which("readelf")
    if not readelf:
        return None, ["readelf not found on PATH"]
    limit, env = parse_ver(max_glibc), {**os.environ, "LC_ALL": "C"}
    highest: tuple[int, ...] | None = None
    highest_str: str | None = None
    violations: list[str] = []
    for elf in collect_elfs(dirs):
        args = [readelf, "-V", "-W", str(elf)]
        versions = {
            m.group(1)
            for m in GLIBC_VER_RE.finditer(
                subprocess.check_output(args, env=env, text=True)
            )
        }
        for v in versions:
            pv = parse_ver(v)
            if highest is None or pv > highest:
                highest, highest_str = pv, v
        bad_vers = sorted((v for v in versions if parse_ver(v) > limit), key=parse_ver)
        if not bad_vers:
            continue
        syms = subprocess.check_output(
            [readelf, "--dyn-syms", "-W", str(elf)], env=env, text=True
        )
        bad_syms = sorted(
            {
                m.group(1)
                for m in GLIBC_SYM_RE.finditer(syms)
                if parse_ver(m.group(2)) > limit
            }
        )
        detail = ", ".join(bad_syms or [f"GLIBC_{v}" for v in bad_vers])
        violations.append(f"{elf.name}: {detail}")
    return highest_str, violations


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--profile", required=True)
    ap.add_argument("--max-rss-mib", type=float, default=0.0)
    ap.add_argument("--max-glibc", default="")
    ap.add_argument("--elf-dir", action="append", default=[])
    ap.add_argument("--taskset", default="")
    ap.add_argument("--stdin", default=None)
    ap.add_argument("command", nargs=argparse.REMAINDER)
    args = ap.parse_args()
    cmd = args.command[1:] if args.command[:1] == ["--"] else args.command
    failed = False
    if cmd:
        rc, kib = run_with_peak_rss(cmd, args.stdin, args.taskset or None)
        print(
            f"[{args.profile}] peak RSS: {kib} KiB ({kib / 1024.0:.2f} MiB) | exit={rc}"
        )
        limit_kib = int(args.max_rss_mib * 1024)
        failed = rc != 0 or (args.max_rss_mib > 0 and kib > limit_kib)
        if args.max_rss_mib > 0 and kib > limit_kib:
            print(
                f"[{args.profile}] FAIL: {kib} KiB > {limit_kib} KiB", file=sys.stderr
            )
    if args.max_glibc and args.elf_dir:
        hi, bad = audit_glibc([Path(d) for d in args.elf_dir], args.max_glibc)
        print(f"[{args.profile}] max GLIBC: {hi or 'none'} (limit {args.max_glibc})")
        for item in bad:
            print(
                f"[{args.profile}] FAIL: GLIBC > {args.max_glibc} in {item}",
                file=sys.stderr,
            )
        failed = failed or bool(bad)
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
