#!/usr/bin/env python3
"""Compile Slang 2026 shader entrypoints to Vulkan 1.1 SPIR-V 1.3 and validate with spirv-val."""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SHADER_DIR = ROOT / "engine" / "client" / "shaders" / "slang"
DEFAULT_OUT_DIR = ROOT / "build" / "slang-spv"

STAGE_MAP: dict[str, str] = {
    "vert": "vertex",
    "frag": "fragment",
    "comp": "compute",
}


def discover_entrypoints(shader_dir: Path) -> list[tuple[Path, str]]:
    """Return sorted ``(path, stage)`` pairs for every ``*.{vert,frag,comp}.slang`` file."""
    entries: list[tuple[Path, str]] = []
    for path in sorted(shader_dir.glob("*.slang")):
        if not path.is_file():
            continue
        stem = path.name.removesuffix(".slang")
        if "." not in stem:
            continue
        stage_ext = stem.rsplit(".", 1)[-1]
        stage = STAGE_MAP.get(stage_ext)
        if stage is not None:
            entries.append((path, stage))
    return entries


def resolve_tool(candidate: str, label: str) -> str:
    """Resolve an executable path via direct path or PATH lookup."""
    resolved = shutil.which(candidate)
    if resolved is None:
        raise RuntimeError(f"{label} executable not found: {candidate}")
    return resolved


def write_bytes_if_changed(target: Path, payload: bytes) -> None:
    """Atomically write bytes to ``target`` only when the content changed."""
    if target.is_file() and target.read_bytes() == payload:
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
        dir=target.parent, prefix=f".{target.name}.", suffix=".tmp", delete=False
    ) as handle:
        handle.write(payload)
        temp_path = Path(handle.name)
    try:
        os.chmod(temp_path, 0o644)
        temp_path.replace(target)
    except BaseException:
        temp_path.unlink(missing_ok=True)
        raise


def compile_and_validate_one(
    slangc: str,
    spirv_opt: str | None,
    spirv_val: str,
    shader_dir: Path,
    source: Path,
    stage: str,
    out_dir: Path,
) -> Path:
    """Compile one Slang 2026 entrypoint to SPIR-V 1.3, optimize for Vulkan 1.1, and validate."""
    spv_name = source.name.removesuffix(".slang") + ".spv"
    final_spv = out_dir / spv_name
    with tempfile.NamedTemporaryFile(
        dir=out_dir, prefix=f".{spv_name}.", suffix=".tmp", delete=False
    ) as handle:
        temp_spv = Path(handle.name)
    try:
        compile_cmd = [
            slangc,
            "-std",
            "2026",
            "-profile",
            "spirv_1_3",
            "-target",
            "spirv",
            "-emit-spirv-directly",
            "-fvk-use-entrypoint-name",
            "-entry",
            "main",
            "-stage",
            stage,
            "-I",
            str(shader_dir),
            str(source),
            "-o",
            str(temp_spv),
        ]
        compile_res = subprocess.run(
            compile_cmd,
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        if compile_res.returncode != 0:
            detail = (compile_res.stdout + compile_res.stderr).strip()
            raise RuntimeError(f"slangc failed for {source.name}:\n{detail}")

        if spirv_opt is not None:
            opt_res = subprocess.run(
                [
                    spirv_opt,
                    "-O",
                    "--strip-debug",
                    "--strip-nonsemantic",
                    "--target-env=vulkan1.1",
                    str(temp_spv),
                    "-o",
                    str(temp_spv),
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
                check=False,
            )
            if opt_res.returncode != 0:
                detail = (opt_res.stdout + opt_res.stderr).strip()
                raise RuntimeError(f"spirv-opt failed for {source.name}:\n{detail}")

        val_res = subprocess.run(
            [spirv_val, "--target-env", "vulkan1.1", str(temp_spv)],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        if val_res.returncode != 0:
            detail = (val_res.stdout + val_res.stderr).strip()
            raise RuntimeError(f"spirv-val failed for {source.name}:\n{detail}")

        payload = temp_spv.read_bytes()
    finally:
        temp_spv.unlink(missing_ok=True)

    write_bytes_if_changed(final_spv, payload)
    return final_spv


def _tool_fingerprint(tool: str | None) -> str:
    """Return a stable compiler identity for cache keys across hosts and upgrades."""
    if not tool:
        return "none"
    try:
        result = subprocess.run(
            [tool, "--version"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
        version = (result.stdout + result.stderr).strip().splitlines()
        if version:
            return version[0].strip()
    except (OSError, subprocess.SubprocessError):
        pass
    return Path(tool).name


def _shader_source_digest(shader_dir: Path) -> str:
    digest = hashlib.sha256(b"slang-cache-v1\0")
    for path in sorted(shader_dir.rglob("*.slang")):
        if not path.is_file():
            continue
        digest.update(path.relative_to(shader_dir).as_posix().encode("utf-8"))
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def _cache_path(
    cache_dir: Path,
    source_digest: str,
    shader_dir: Path,
    source: Path,
    stage: str,
    tool_key: str,
) -> Path:
    key = hashlib.sha256(
        "\0".join(
            [
                "slang-cache-v1",
                source_digest,
                source.relative_to(shader_dir).as_posix(),
                stage,
                tool_key,
            ]
        ).encode("utf-8")
    ).hexdigest()
    return cache_dir / f"{source.name.removesuffix('.slang')}-{key[:32]}.spv"


def compile_all(
    shader_dir: Path,
    out_dir: Path,
    slangc: str,
    spirv_opt: str | None,
    spirv_val: str,
    jobs: int | None,
    cache_dir: Path | None = None,
) -> list[Path]:
    """Compile and validate every discovered Slang entrypoint in deterministic order."""
    entrypoints = discover_entrypoints(shader_dir)
    if not entrypoints:
        raise RuntimeError(
            f"no *.{{vert,frag,comp}}.slang entrypoints found in {shader_dir}"
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    pending: list[tuple[Path, str, Path, Path]] = []
    outputs: list[Path] = []
    source_digest = _shader_source_digest(shader_dir) if cache_dir is not None else ""
    tool_key = (
        "\0".join(
            [
                _tool_fingerprint(slangc),
                _tool_fingerprint(spirv_opt),
                _tool_fingerprint(spirv_val),
            ]
        )
        if cache_dir is not None
        else ""
    )
    for source, stage in entrypoints:
        final_spv = out_dir / (source.name.removesuffix(".slang") + ".spv")
        cache_path = (
            _cache_path(
                cache_dir,
                source_digest,
                shader_dir,
                source,
                stage,
                tool_key,
            )
            if cache_dir is not None
            else None
        )
        if cache_path is not None and cache_path.is_file():
            write_bytes_if_changed(final_spv, cache_path.read_bytes())
            outputs.append(final_spv)
        else:
            pending.append((source, stage, final_spv, cache_path or Path()))
    if pending:
        max_workers = (
            jobs
            if jobs is not None and jobs > 0
            else min(len(pending), os.cpu_count() or 1)
        )
        with ThreadPoolExecutor(max_workers=max_workers) as pool:
            futures = [
                (
                    source,
                    final_spv,
                    cache_path,
                    pool.submit(
                        compile_and_validate_one,
                        slangc,
                        spirv_opt,
                        spirv_val,
                        shader_dir,
                        source,
                        stage,
                        out_dir,
                    ),
                )
                for source, stage, final_spv, cache_path in pending
            ]
            errors: list[str] = []
            for source, final_spv, cache_path, future in futures:
                try:
                    future.result()
                except RuntimeError as exc:
                    errors.append(str(exc))
                    continue
                outputs.append(final_spv)
                if cache_dir is not None:
                    cache_dir.mkdir(parents=True, exist_ok=True)
                    payload = final_spv.read_bytes()
                    with tempfile.NamedTemporaryFile(
                        dir=cache_dir,
                        prefix=f".{cache_path.name}.",
                        suffix=".tmp",
                        delete=False,
                    ) as handle:
                        handle.write(payload)
                        temporary = Path(handle.name)
                    try:
                        os.chmod(temporary, 0o644)
                        temporary.replace(cache_path)
                    except BaseException:
                        temporary.unlink(missing_ok=True)
                        raise
        if errors:
            raise RuntimeError("\n\n".join(errors))
    return outputs


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--shader-dir",
        type=Path,
        default=DEFAULT_SHADER_DIR,
        help="Directory containing Slang 2026 shader modules and entrypoints.",
    )
    parser.add_argument(
        "--out",
        "--output",
        dest="out_dir",
        type=Path,
        default=DEFAULT_OUT_DIR,
        help="Build output directory for compiled .spv binaries.",
    )
    parser.add_argument(
        "--slangc",
        default=os.environ.get("SLANGC", "slangc"),
        help="Path or executable name for slangc.",
    )
    parser.add_argument(
        "--spirv-opt",
        default=os.environ.get("SPIRV_OPT", "spirv-opt"),
        help="Optional path or executable name for spirv-opt (auto-detected if present).",
    )
    parser.add_argument(
        "--no-spirv-opt",
        action="store_true",
        help="Skip the spirv-opt -O optimization pass.",
    )
    parser.add_argument(
        "--spirv-val",
        default=os.environ.get("SPIRV_VAL", "spirv-val"),
        help="Path or executable name for spirv-val.",
    )
    parser.add_argument(
        "--stamp",
        type=Path,
        default=None,
        help="Optional stamp file touched on successful compilation and validation.",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=None,
        help="Maximum parallel compilation workers.",
    )
    parser.add_argument(
        "--cache-dir",
        type=Path,
        default=None,
        help="Directory for cached SPIR-V keyed by shader contents and tool versions.",
    )
    parser.add_argument(
        "--no-cache",
        action="store_true",
        help="Disable the incremental shader cache.",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        slangc = resolve_tool(args.slangc, "slangc")
        spirv_opt = None if args.no_spirv_opt else shutil.which(args.spirv_opt)
        spirv_val = resolve_tool(args.spirv_val, "spirv-val")
        cache_dir = None
        if not args.no_cache:
            cache_env = os.environ.get("BOF3_SLANG_CACHE")
            cache_dir = (
                args.cache_dir.resolve()
                if args.cache_dir is not None
                else (
                    Path(cache_env)
                    if cache_env
                    else DEFAULT_OUT_DIR.parent / "slang-cache"
                )
            )
        outputs = compile_all(
            args.shader_dir.resolve(),
            args.out_dir.resolve(),
            slangc,
            spirv_opt,
            spirv_val,
            args.jobs,
            cache_dir,
        )
    except (OSError, RuntimeError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    if args.stamp is not None:
        args.stamp.parent.mkdir(parents=True, exist_ok=True)
        args.stamp.touch()

    print(
        f"slang: compiled and validated {len(outputs)} entrypoint(s) -> {args.out_dir}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
