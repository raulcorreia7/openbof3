#!/usr/bin/env python3
"""Build pinned bof3-decomp 32ed89c023083eaf3237d56a41acf7e3eb113671 isolated.

Uses git archive, local tools (no downloads), decomp disc/setup/CMake checks;
re-runs reuse existing outputs; --disc-image publishes the verified CUE+BIN.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path
from typing import Any

import tomllib

ROOT = Path(__file__).resolve().parents[1]
PIN = "32ed89c023083eaf3237d56a41acf7e3eb113671"
EXPECTED_IMAGES = 428
FILE_LINE = re.compile(r'^\s*FILE\s+"([^"]+)"', re.IGNORECASE | re.MULTILINE)
DONOR_REQUIRED = (
    ".venv/bin/python",
    ".venv/bin/ninja",
    "toolchains/gcc-2.7.2-psx/gcc",
    "toolchains/gcc-2.7.2-psx/cc1",
    "toolchains/psn00b_toolchain/bin/mipsel-none-elf-as",
    "toolchains/psn00b_toolchain/bin/mipsel-none-elf-ld",
    "toolchains/psn00b_toolchain/bin/mipsel-none-elf-objcopy",
    "toolchains/psyq/3.7/.source-sha256",
    "third_party/maspsx/maspsx.py",
)


class BuildError(RuntimeError):
    """A user-facing build failure."""


def run(
    command: list[str], cwd: Path | None = None, env: dict[str, str] | None = None
) -> None:
    try:
        subprocess.run(command, cwd=cwd, env=env, check=True)
    except subprocess.CalledProcessError as error:
        detail = " ".join(command)
        raise BuildError(f"command failed ({error.returncode}): {detail}") from error


def git_env() -> dict[str, str]:
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env["GIT_OPTIONAL_LOCKS"] = "0"
    return env


def marker(output: Path, name: str, value: str | None = None) -> str | None:
    path = output / name
    if value is None:
        return path.read_text().strip() if path.is_file() else None
    path.write_text(value)


def has_commit(repo: Path, commit: str) -> bool:
    command = ["git", "-C", str(repo), "rev-parse", "--verify", "--quiet"]
    command += [f"{commit}^{{commit}}"]
    proc = subprocess.run(
        command, env=git_env(), capture_output=True, text=True, check=False
    )
    return proc.returncode == 0 and proc.stdout.strip() == commit


def resolve_git_source(value: str) -> Path:
    """Resolve 'git' (../decomp then build/reference-cache) or a local repo."""
    if value.lower() in ("git", "auto"):
        for candidate in (ROOT.parent / "decomp", ROOT / "build" / "reference-cache"):
            if candidate.exists() and has_commit(candidate, PIN):
                return candidate.resolve()
        raise BuildError(f"no local git source contains {PIN}; pass --source PATH")
    source = Path(value).expanduser()
    if not source.is_absolute() and not source.exists():
        for base in (Path.cwd(), ROOT):
            if (base / source).exists():
                source = base / source
                break
    source = source.resolve()
    if not source.exists():
        raise BuildError(f"git source does not exist: {source}")
    if not has_commit(source, PIN):
        raise BuildError(f"{source} does not contain pinned commit {PIN}")
    return source


def missing_tools(path: Path) -> list[str]:
    missing = [rel for rel in DONOR_REQUIRED if not (path / rel).exists()]
    if not any((path / "toolchains/psyq").rglob("*.o")):
        missing.append("toolchains/psyq/**/*.o")
    return missing


def find_donor(source: Path) -> Path:
    checked, problems = [], []
    candidates = (source, ROOT.parent / "decomp", ROOT / "build" / "reference-cache")
    for candidate in candidates:
        path = candidate.resolve()
        if path in checked or not (
            (path / "toolchains").is_dir() or (path / ".venv").is_dir()
        ):
            continue
        checked.append(path)
        if not (missing := missing_tools(path)):
            return path
        problems.append(f"{path}: {', '.join(missing)}")
    if not checked:
        raise BuildError("no local toolchain checkout found (no downloads)")
    raise BuildError(f"local toolchains are incomplete ({'; '.join(problems)})")


def ensure_source(source: Path, output: Path) -> None:
    out, src = output.resolve(), source.resolve()
    if out == src or out.is_relative_to(src) or src.is_relative_to(out):
        raise BuildError(f"output {out} overlaps read-only git source {src}")
    output.mkdir(parents=True, exist_ok=True)
    names = ("CMakeLists.txt", "config/disc.toml", "tools/build/setup.py")
    required = [output / n for n in names]
    if marker(output, ".source-commit") == PIN and all(p.is_file() for p in required):
        return
    if any(output.iterdir()):
        raise BuildError(f"expected a fresh or matching build directory at {output}")
    print(f"build_psx: extracting {PIN} from {source} into {output}")
    archive_file = output / ".source-archive.tar.tmp"
    try:
        git = ["git", "-C", str(source), "archive", "--format=tar"]
        run([*git, f"--output={archive_file}", PIN], cwd=ROOT, env=git_env())
        with tarfile.open(archive_file, mode="r:") as archive:
            archive.extractall(output, members=archive.getmembers(), filter="data")
    except (OSError, tarfile.TarError) as error:
        raise BuildError(f"cannot extract source archive: {error}") from error
    finally:
        archive_file.unlink(missing_ok=True)
    marker(output, ".source-commit", PIN)


def ensure_local_tools(donor: Path, output: Path) -> None:
    if marker(output, ".tools-donor") == str(donor) and not missing_tools(output):
        return
    print(f"build_psx: copying local toolchains and environment from {donor}")
    ignore = shutil.ignore_patterns("__pycache__", ".git", "downloads", "*.pyc")

    def copy(source: Path, destination: Path) -> None:
        source = source.resolve() if source.is_symlink() else source
        shutil.copytree(source, destination, True, ignore=ignore, dirs_exist_ok=True)

    for name in ("gcc-2.7.2-psx", "psn00b_toolchain", "psyq", "psyq-compilers"):
        if (donor / "toolchains" / name).exists():
            copy(donor / "toolchains" / name, output / "toolchains" / name)
    copy(donor / "third_party/maspsx", output / "third_party/maspsx")
    venv = donor / ".venv"
    venv = venv.resolve() if venv.is_symlink() else venv
    copy(venv, output / ".venv")
    old, new = str(venv.resolve()).encode(), str((output / ".venv").resolve()).encode()
    for path in (output / ".venv/bin").iterdir() if old != new else ():
        if path.is_symlink() or not path.is_file() or path.stat().st_size > 2 << 20:
            continue
        data = path.read_bytes()
        if old in data and b"\0" not in data[:1024]:
            path.write_bytes(data.replace(old, new))
    if missing := missing_tools(output):
        raise BuildError(f"copied local tools are incomplete: {', '.join(missing)}")
    marker(output, ".tools-donor", str(donor))


def ensure_symlink(source: Path, destination: Path) -> None:
    target = source.resolve()
    if destination.exists() and not destination.is_symlink():
        if destination.is_file() and destination.samefile(target):
            return
        raise BuildError(f"{destination} is not a link to {target}")
    if destination.is_symlink():
        if destination.resolve() == target:
            return
        destination.unlink()
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.symlink_to(target)


def sha1_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha1").hexdigest()


def verify_disc(output: Path, disc_arg: Path) -> tuple[Path, list[Path], Any]:
    cue = disc_arg.expanduser().resolve()
    manifest = tomllib.loads((output / "config/disc.toml").read_text(encoding="utf-8"))
    cue_meta, tracks_meta = manifest["disc"]["cue"], manifest["disc"]["tracks"]
    if not cue.is_file() or cue.stat().st_size != cue_meta["size"]:
        raise BuildError(f"retail CUE is missing or wrong size: {cue}")
    if sha1_file(cue) != cue_meta["sha1"]:
        raise BuildError(f"retail CUE differs from the manifest: {cue}")
    expected = [str(track["name"]) for track in tracks_meta]
    names = FILE_LINE.findall(cue.read_text(encoding="utf-8", errors="ignore"))
    if len(expected) != 2 or names != expected:
        raise BuildError(f"CUE tracks are {names}; expected {expected}")
    media, tracks = output / "inputs/external", []
    ensure_symlink(cue, media / str(cue_meta["name"]))
    for name in names:
        track = (cue.parent / name).resolve()
        if Path(name).name != name or not track.is_file():
            raise BuildError(f"retail track is missing or not a plain name: {name}")
        ensure_symlink(track, media / name)
        tracks.append(track)
    return cue, tracks, manifest


def build_environment(output: Path) -> dict[str, str]:
    bad = {"BOF3_CLI", "PYTHONPATH", "PYTHONHOME"}
    env = {k: v for k, v in os.environ.items() if k not in bad and k[:4] != "PSX_"}
    env["PATH"] = f"{output / '.venv/bin'}{os.pathsep}{env.get('PATH', '')}"
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["GIT_OPTIONAL_LOCKS"] = "0"
    env["BOF3_CC_CACHE"] = "1"
    env["BOF3_CC_CACHE_DIR"] = str(output / "build/cc-cache")
    env["TMPDIR"] = str(output / "build/tmp")
    (output / "build/tmp").mkdir(parents=True, exist_ok=True)
    return env


def configure(output: Path, env: dict[str, str]) -> tuple[Path, str]:
    cmake = shutil.which("cmake", path=env.get("PATH"))
    if cmake is None:
        raise BuildError("cmake not found on PATH")
    build_dir = output / "build/cmake"
    if not (build_dir / "build.ninja").is_file():
        print("build_psx: configuring isolated CMake/Ninja tree")
        run([cmake, "-G", "Ninja", "-B", "build/cmake", "-S", "."], output, env)
    manifest = build_dir / "images.sha1"
    lines = manifest.read_text().splitlines() if manifest.is_file() else []
    count = len([line for line in lines if line.strip()])
    if count != EXPECTED_IMAGES:
        raise BuildError(f"expected {EXPECTED_IMAGES} checksums, found {count}")
    return build_dir, cmake


def publish_disc(
    output: Path, manifest: Any, destination: Path, inputs: set[Path]
) -> None:
    rebuilt = output / "build/disc-rebuild/disc"
    cue_meta, tracks_meta = manifest["disc"]["cue"], manifest["disc"]["tracks"]
    names = [str(cue_meta["name"])] + [str(t["name"]) for t in tracks_meta]
    metas = [cue_meta, *tracks_meta]
    sources = [rebuilt / n for n in names]
    if missing := [s for s in sources if not s.is_file()]:
        raise BuildError(f"rebuilt disc file is missing: {missing[0]}")
    dest = destination.expanduser()
    dest = (dest if dest.is_absolute() else Path.cwd() / dest).resolve()
    as_cue = dest.suffix.lower() == ".cue"
    if not as_cue and dest.exists() and not dest.is_dir():
        raise BuildError(f"--disc-image is not a directory: {dest}")
    folder = dest.parent if as_cue else dest
    targets = [dest if as_cue else folder / names[0], *[folder / n for n in names[1:]]]
    for target in targets:
        if target.resolve() in inputs or (
            target.exists() and any(target.samefile(p) for p in inputs)
        ):
            raise BuildError(f"refusing to overwrite input disc file: {target}")
        if target.exists() and target.is_dir():
            raise BuildError(f"disc image target is a directory: {target}")
    for source, target, meta in zip(sources, targets, metas, strict=True):
        unchanged = target.is_file() and target.stat().st_size == meta["size"]
        if unchanged and sha1_file(target) == meta["sha1"]:
            continue
        if target.exists() or target.is_symlink():
            raise BuildError(f"existing output differs from verified disc: {target}")
        target.parent.mkdir(parents=True, exist_ok=True)
        temporary = target.with_name(f".{target.name}.tmp-{os.getpid()}")
        try:
            shutil.copy2(source, temporary)
            os.replace(temporary, target)
        finally:
            temporary.unlink(missing_ok=True)
    print(f"build_psx: verified rebuilt disc published to {dest}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc", required=True, type=Path, help="retail USA CUE+BIN")
    parser.add_argument("--source", default="git", help="local git repo or 'git'")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--output", type=Path, default=Path("build/psx"))
    parser.add_argument("--disc-image", type=Path)
    args = parser.parse_args(argv)
    if args.jobs < 1:
        print("build_psx: error: --jobs must be >= 1", file=sys.stderr)
        return 2
    raw_out = args.output.expanduser()
    output = (raw_out if raw_out.is_absolute() else Path.cwd() / raw_out).resolve()
    try:
        source = resolve_git_source(args.source)
        donor = find_donor(source)
        if (
            output == donor
            or output.is_relative_to(donor)
            or donor.is_relative_to(output)
        ):
            raise BuildError(f"output overlaps toolchain donor {donor}")
        ensure_source(source, output)
        ensure_local_tools(donor, output)
        env = build_environment(output)
        cue, tracks, manifest = verify_disc(output, args.disc)
        python = str(output / ".venv/bin/python")
        run([python, "-B", "tools/build/disc.py", "verify", "--no-images"], output, env)
        run([python, "-B", "tools/build/setup.py"], output, env)
        build_dir, cmake = configure(output, env)
        print(f"build_psx: checking {EXPECTED_IMAGES} images (-j{args.jobs})")
        target = [cmake, "--build", str(build_dir), "-j", str(args.jobs), "--target"]
        run([*target, "check"], output, env)
        print(f"build_psx: {EXPECTED_IMAGES} images match retail SHA-1")
        if args.disc_image is None:
            print("build_psx: disc rebuild not requested")
            return 0
        print("build_psx: rebuilding and verifying the disc")
        run([*target, "disc"], output, env)
        publish_disc(output, manifest, args.disc_image, {cue, *tracks})
    except (BuildError, OSError, shutil.Error, tomllib.TOMLDecodeError) as error:
        print(f"build_psx: error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
