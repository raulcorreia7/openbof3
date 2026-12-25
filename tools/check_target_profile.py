#!/usr/bin/env python3
"""Measure target-profile peak RSS (optional CPU/memory caps) and audit ELF GLIBC versions."""

from __future__ import annotations

import argparse
import os
import re
import resource
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

GLIBC_VER_RE = re.compile(r"\bGLIBC_(\d+(?:\.\d+)+)\b")
GLIBC_SYM_RE = re.compile(r"\s(\S+@GLIBC_(\d+(?:\.\d+)+))\b")
DEFAULT_VULKAN_ICD_DIRS = (
    Path("/etc/vulkan/icd.d"),
    Path("/usr/share/vulkan/icd.d"),
    Path("/usr/local/share/vulkan/icd.d"),
)
_SOFTWARE_ICD_TOKENS = ("lvp", "llvmpipe", "swiftshader")
_ARCH32_ICD_TOKENS = ("i686", "i386")


@dataclass(frozen=True)
class TargetProfile:
    name: str
    cores: int
    cpu_quota: str | None
    memory_max: str | None
    max_rss_mib: float
    max_glibc: str = ""


PROFILES: dict[str, TargetProfile] = {
    "rpi3": TargetProfile(
        name="rpi3",
        cores=4,
        cpu_quota="200%",
        memory_max="512M",
        max_rss_mib=256.0,
    ),
    "steamdeck": TargetProfile(
        name="steamdeck",
        cores=4,
        cpu_quota=None,
        memory_max="1024M",
        max_rss_mib=512.0,
        max_glibc="2.41",
    ),
    "low-end": TargetProfile(
        name="low-end",
        cores=2,
        cpu_quota="150%",
        memory_max="384M",
        max_rss_mib=192.0,
    ),
}


def parse_ver(text: str) -> tuple[int, ...]:
    return tuple(int(p) for p in text.split("."))


def _icd_sort_key(path: Path) -> tuple[int, int, str]:
    name = path.name.lower()
    is_sw = int(any(tok in name for tok in _SOFTWARE_ICD_TOKENS))
    is_32 = int(any(tok in name for tok in _ARCH32_ICD_TOKENS))
    return (is_sw, is_32, name)


def _list_icd_files(search_dirs: tuple[Path, ...]) -> list[Path]:
    seen: set[Path] = set()
    files: list[Path] = []
    for icd_dir in search_dirs:
        if not icd_dir.is_dir():
            continue
        for entry in sorted(icd_dir.glob("*.json")):
            resolved = entry.resolve()
            if resolved not in seen and resolved.is_file():
                seen.add(resolved)
                files.append(resolved)
    return sorted(files, key=_icd_sort_key)


def _icd_from_env(env: dict[str, str]) -> Path | None:
    for var in ("VK_DRIVER_FILES", "VK_ICD_FILENAMES"):
        for part in env.get(var, "").split(os.pathsep):
            if part and Path(part).is_file():
                return Path(part).resolve()
    return None


def resolve_single_icd(
    spec: str,
    search_dirs: tuple[Path, ...] = DEFAULT_VULKAN_ICD_DIRS,
    env: dict[str, str] | None = None,
) -> Path | None:
    """Resolve a single Vulkan ICD JSON file to avoid dual-GPU RSS inflation."""
    active_env = os.environ if env is None else env
    if spec == "auto":
        env_icd = _icd_from_env(active_env)
        if env_icd is not None:
            return env_icd
        candidates = _list_icd_files(search_dirs)
        return candidates[0] if candidates else None

    candidate = Path(spec)
    if candidate.is_file():
        return candidate.resolve()
    needle = spec.lower()
    candidates = _list_icd_files(search_dirs)
    for entry in candidates:
        if entry.name.lower() == needle:
            return entry
    matches = [entry for entry in candidates if needle in entry.name.lower()]
    if matches:
        return matches[0]
    raise ValueError(f"Vulkan ICD not found: {spec}")


def _affinity_spec(cores: int) -> str | None:
    if cores < 1:
        return None
    if hasattr(os, "sched_getaffinity"):
        available = sorted(os.sched_getaffinity(0))
    else:
        available = list(range(os.cpu_count() or 0))
    chosen = available[:cores]
    if not chosen:
        return None
    if chosen == list(range(chosen[0], chosen[0] + len(chosen))):
        return f"{chosen[0]}-{chosen[-1]}" if len(chosen) > 1 else str(chosen[0])
    return ",".join(str(cpu) for cpu in chosen)


def _systemd_scope_usable() -> bool:
    if not sys.platform.startswith("linux") or not shutil.which("systemd-run"):
        return False
    try:
        proc = subprocess.run(
            ["systemd-run", "--user", "--scope", "--quiet", "true"],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=5,
            check=False,
        )
    except (OSError, subprocess.SubprocessError):
        return False
    return proc.returncode == 0


def _quota_to_cpus(cpu_quota: str | None, cores: int) -> str | None:
    if cpu_quota and cpu_quota.endswith("%"):
        try:
            pct = float(cpu_quota[:-1])
        except ValueError:
            pct = 0.0
        if pct > 0.0:
            cpus = pct / 100.0
            return (
                str(int(cpus))
                if cpus.is_integer()
                else f"{cpus:.2f}".rstrip("0").rstrip(".")
            )
    return str(cores) if cores > 0 else None


def detect_container_runtime() -> str | None:
    for candidate in ("podman", "docker"):
        if shutil.which(candidate):
            return candidate
    return None


def _dedupe_mounts(mounts: list[tuple[Path, str]] | None) -> list[tuple[Path, str]]:
    if not mounts:
        return []
    result: list[tuple[Path, str]] = []
    by_path: dict[Path, int] = {}
    for src, mode in mounts:
        resolved = src.resolve()
        if resolved in by_path:
            idx = by_path[resolved]
            if mode == "rw" and result[idx][1] != "rw":
                result[idx] = (resolved, "rw")
            continue
        by_path[resolved] = len(result)
        result.append((resolved, mode))
    return result


def _wrap_container_command(
    cmd: list[str],
    container_image: str,
    cpu_quota: str | None,
    memory_max: str | None,
    cores: int,
    use_stdin: bool,
    env_overrides: dict[str, str] | None,
    mounts: list[tuple[Path, str]] | None,
    workdir: Path | None,
) -> tuple[list[str], list[str]]:
    runtime = detect_container_runtime()
    if not runtime:
        raise RuntimeError(
            "Container runtime not found (need podman or docker for --container)"
        )
    wrapped = [runtime, "run", "--rm", "--network=none"]
    if use_stdin:
        wrapped.append("-i")
    notes = [f"image={container_image}"]
    cpus = _quota_to_cpus(cpu_quota, cores)
    if cpus:
        wrapped.extend(["--cpus", cpus])
        notes.append(f"cpus={cpus}")
    if memory_max:
        wrapped.extend(["--memory", memory_max, "--memory-swap", memory_max])
        notes.append(f"memory={memory_max}")
    for mount_path, mode in _dedupe_mounts(mounts):
        wrapped.extend(["-v", f"{mount_path}:{mount_path}:{mode}"])
    if workdir is not None:
        wrapped.extend(["-w", str(workdir.resolve())])
    for key, value in (env_overrides or {}).items():
        wrapped.extend(["-e", f"{key}={value}"])
    wrapped.append(container_image)
    wrapped.extend(cmd)
    return wrapped, [f"{Path(runtime).name}(" + ",".join(notes) + ")"]


def _wrap_host_command(
    cmd: list[str],
    taskset: str | None,
    cpu_quota: str | None,
    memory_max: str | None,
    cores: int,
    use_systemd: bool,
    use_affinity: bool,
) -> tuple[list[str], list[str]]:
    wrapped = list(cmd)
    wrappers: list[str] = []
    if use_affinity and sys.platform.startswith("linux") and shutil.which("taskset"):
        spec = taskset or (_affinity_spec(cores) if cores > 0 else None)
        if spec:
            wrapped = ["taskset", "-c", spec, *wrapped]
            wrappers.append(f"taskset -c {spec}")
    if use_systemd and (cpu_quota or memory_max) and _systemd_scope_usable():
        scope = ["systemd-run", "--user", "--scope", "--quiet"]
        notes: list[str] = []
        if cpu_quota:
            scope.extend(["-p", f"CPUQuota={cpu_quota}"])
            notes.append(f"CPUQuota={cpu_quota}")
        if memory_max:
            scope.extend(["-p", f"MemoryMax={memory_max}"])
            notes.append(f"MemoryMax={memory_max}")
        wrapped = [*scope, "--", *wrapped]
        wrappers.append("systemd-run(" + ",".join(notes) + ")")
    return wrapped, wrappers


def wrap_command(
    cmd: list[str],
    *,
    taskset: str | None = None,
    cpu_quota: str | None = None,
    memory_max: str | None = None,
    cores: int = 0,
    use_systemd: bool = True,
    use_affinity: bool = True,
    container_image: str | None = None,
    use_stdin: bool = False,
    env_overrides: dict[str, str] | None = None,
    mounts: list[tuple[Path, str]] | None = None,
    workdir: Path | None = None,
) -> tuple[list[str], list[str]]:
    if container_image:
        return _wrap_container_command(
            cmd,
            container_image,
            cpu_quota,
            memory_max,
            cores,
            use_stdin,
            env_overrides,
            mounts,
            workdir,
        )
    return _wrap_host_command(
        cmd, taskset, cpu_quota, memory_max, cores, use_systemd, use_affinity
    )


def run_with_peak_rss(
    cmd: list[str],
    stdin_text: str | None,
    taskset: str | None,
    *,
    env: dict[str, str] | None = None,
    already_wrapped: bool = False,
) -> tuple[int, int]:
    if not already_wrapped and taskset and shutil.which("taskset"):
        cmd = ["taskset", "-c", taskset, *cmd]
    pipe = subprocess.PIPE if stdin_text is not None else subprocess.DEVNULL
    proc = subprocess.Popen(cmd, stdin=pipe, text=True, env=env)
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


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--profile", required=True)
    ap.add_argument("--max-rss-mib", type=float, default=None)
    ap.add_argument("--max-glibc", default=None)
    ap.add_argument("--elf-dir", action="append", default=[])
    ap.add_argument("--taskset", default="")
    ap.add_argument("--cpu-quota", default=None)
    ap.add_argument("--memory-max", default=None)
    ap.add_argument("--no-systemd", action="store_true")
    ap.add_argument("--no-affinity", action="store_true")
    ap.add_argument(
        "--single-icd",
        nargs="?",
        const="auto",
        default=None,
        metavar="PATH_OR_NAME",
        help="Pin a single Vulkan ICD JSON (auto or file/name).",
    )
    ap.add_argument(
        "--container",
        default=None,
        metavar="IMAGE",
        help="Run inside podman/docker with --cpus, --memory, and --memory-swap.",
    )
    ap.add_argument("--stdin", default=None)
    ap.add_argument("command", nargs=argparse.REMAINDER)
    return ap


def resolve_settings(args: argparse.Namespace) -> dict[str, object]:
    profile = PROFILES.get(args.profile)
    max_rss_mib = (
        args.max_rss_mib
        if args.max_rss_mib is not None
        else (profile.max_rss_mib if profile else 0.0)
    )
    max_glibc = (
        args.max_glibc
        if args.max_glibc is not None
        else (profile.max_glibc if profile else "")
    )
    cpu_quota = (
        args.cpu_quota
        if args.cpu_quota is not None
        else (profile.cpu_quota if profile else None)
    )
    memory_max = (
        args.memory_max
        if args.memory_max is not None
        else (profile.memory_max if profile else None)
    )
    cores = profile.cores if profile else 0
    return {
        "max_rss_mib": max_rss_mib,
        "max_glibc": max_glibc,
        "cpu_quota": cpu_quota,
        "memory_max": memory_max,
        "cores": cores,
    }


def _collect_container_mounts(
    cmd: list[str], cwd: Path, icd_path: Path | None
) -> list[tuple[Path, str]]:
    mounts: list[tuple[Path, str]] = [(cwd, "rw")]
    for token in cmd:
        if os.sep not in token:
            continue
        path = Path(token)
        if path.is_file():
            mounts.append((path.parent, "ro"))
        elif path.is_dir():
            mounts.append((path, "ro"))
    if icd_path is not None:
        mounts.append((icd_path.parent, "ro"))
    return mounts


def _run_profiled_command(
    args: argparse.Namespace, cmd: list[str], settings: dict[str, object]
) -> int | bool:
    max_rss_mib = float(settings["max_rss_mib"])
    cpu_quota = settings["cpu_quota"]
    memory_max = settings["memory_max"]
    cores = int(settings["cores"])
    try:
        icd_path = resolve_single_icd(args.single_icd) if args.single_icd else None
        env_overrides: dict[str, str] = {}
        if icd_path is not None:
            env_overrides["VK_DRIVER_FILES"] = str(icd_path)
            env_overrides["VK_ICD_FILENAMES"] = str(icd_path)
        cwd = Path.cwd().resolve()
        wrapped_cmd, wrappers = wrap_command(
            cmd,
            taskset=args.taskset or None,
            cpu_quota=str(cpu_quota) if cpu_quota else None,
            memory_max=str(memory_max) if memory_max else None,
            cores=cores,
            use_systemd=not args.no_systemd,
            use_affinity=not args.no_affinity,
            container_image=args.container,
            use_stdin=args.stdin is not None,
            env_overrides=env_overrides if args.container else None,
            mounts=_collect_container_mounts(cmd, cwd, icd_path)
            if args.container
            else None,
            workdir=cwd if args.container else None,
        )
    except (ValueError, RuntimeError) as exc:
        print(f"[{args.profile}] FAIL: {exc}", file=sys.stderr)
        return 2

    env = os.environ.copy()
    env.update(env_overrides)
    if wrappers:
        print(f"[{args.profile}] wrappers: {', '.join(wrappers)}")
    if icd_path is not None:
        print(f"[{args.profile}] single ICD: {icd_path}")
    rc, kib = run_with_peak_rss(
        wrapped_cmd,
        args.stdin,
        None,
        env=env,
        already_wrapped=True,
    )
    print(f"[{args.profile}] peak RSS: {kib} KiB ({kib / 1024.0:.2f} MiB) | exit={rc}")
    limit_kib = int(max_rss_mib * 1024)
    if max_rss_mib > 0 and kib > limit_kib:
        print(f"[{args.profile}] FAIL: {kib} KiB > {limit_kib} KiB", file=sys.stderr)
        return True
    return rc != 0


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    cmd = args.command[1:] if args.command[:1] == ["--"] else args.command
    settings = resolve_settings(args)
    max_glibc = str(settings["max_glibc"])
    failed = False

    if cmd:
        outcome = _run_profiled_command(args, cmd, settings)
        if isinstance(outcome, int) and not isinstance(outcome, bool):
            return outcome
        failed = bool(outcome)
    if max_glibc and args.elf_dir:
        hi, bad = audit_glibc([Path(d) for d in args.elf_dir], max_glibc)
        print(f"[{args.profile}] max GLIBC: {hi or 'none'} (limit {max_glibc})")
        for item in bad:
            print(
                f"[{args.profile}] FAIL: GLIBC > {max_glibc} in {item}",
                file=sys.stderr,
            )
        failed = failed or bool(bad)
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
