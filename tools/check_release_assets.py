#!/usr/bin/env python3
"""Reject retail disc images, memory cards, user source configs, and retail ROM bytes from web release assets.

Usage: check_release_assets.py <directory-or-archive>...

Directories (such as a staged `/public` web root) are walked recursively. `.zip`, `.pk4`, `.tar.gz`,
and `.tgz` archives are inspected member by member, including nested `.zip`/`.pk4` packs.
"""

from __future__ import annotations

import argparse
import io
import posixpath
import sys
import tarfile
import zipfile
from collections.abc import Iterator
from pathlib import Path

# Retail disc images, cue sheets, compressed disc formats, and PS1 memory cards or saves.
FORBIDDEN_EXTENSIONS = (
    ".7z",
    ".bin",
    ".ccd",
    ".chd",
    ".cue",
    ".ecm",
    ".img",
    ".iso",
    ".mcd",
    ".mcr",
    ".mdf",
    ".mds",
    ".pbp",
    ".srm",
    ".sub",
)
# A user's sources.toml points at private disc locations; only the `.example` template may ship.
FORBIDDEN_NAMES = ("sources.toml",)
PACK_EXTENSIONS = (".zip", ".pk4")

CD_SECTOR_SYNC = b"\x00" + b"\xff" * 10 + b"\x00"
ISO9660_PVD = b"\x01CD001"
ISO9660_PVD_OFFSETS = (16 * 2048, 16 * 2352 + 16, 16 * 2352 + 24)
PSX_EXE_MAGIC = b"PS-X EXE"
CHD_MAGIC = b"MComprHD"
ECM_MAGIC = b"ECM\x00"
PBP_MAGIC = b"\x00PBP"
MEMORY_CARD_MAGIC = b"MC"
MEMORY_CARD_BYTES = 128 * 1024
HEADER_PROBE_BYTES = max(ISO9660_PVD_OFFSETS) + len(ISO9660_PVD)


def _normalize(name: str) -> str:
    return posixpath.normpath(name.replace("\\", "/")).lstrip("./").lower()


def forbidden_name_reason(name: str) -> str | None:
    """Return why an asset path is forbidden by name, or None when the name is allowed."""
    base = posixpath.basename(_normalize(name))
    if base in FORBIDDEN_NAMES:
        return "user sources.toml (ship sources.toml.example only)"
    if base.endswith(FORBIDDEN_EXTENSIONS):
        return "retail disc image, cue sheet, or memory card extension"
    return None


def retail_bytes_reason(header: bytes, size: int) -> str | None:
    """Return why a file header looks like retail disc, executable, or save bytes, or None."""
    if header.startswith(CD_SECTOR_SYNC):
        return "raw CD sector sync pattern"
    if any(
        header[offset : offset + len(ISO9660_PVD)] == ISO9660_PVD
        for offset in ISO9660_PVD_OFFSETS
    ):
        return "ISO 9660 primary volume descriptor"
    for magic, label in (
        (PSX_EXE_MAGIC, "PS-X EXE executable header"),
        (CHD_MAGIC, "CHD compressed disc header"),
        (ECM_MAGIC, "ECM disc image header"),
        (PBP_MAGIC, "PBP disc container header"),
    ):
        if header.startswith(magic):
            return label
    if size == MEMORY_CARD_BYTES and header.startswith(MEMORY_CARD_MAGIC):
        return "PS1 memory card image"
    return None


def check_entry(label: str, header: bytes, size: int) -> list[str]:
    """Return violations for one asset given its path label, leading bytes, and total size."""
    violations = []
    if reason := forbidden_name_reason(label):
        violations.append(f"{label}: {reason}")
    if reason := retail_bytes_reason(header, size):
        violations.append(f"{label}: {reason}")
    return violations


def check_pack_bytes(data: bytes, label: str) -> list[str]:
    """Inspect a zip-compatible pack payload member by member."""
    try:
        pack = zipfile.ZipFile(io.BytesIO(data))
    except zipfile.BadZipFile:
        return [f"{label}: unreadable zip-compatible pack"]
    violations: list[str] = []
    with pack:
        for info in pack.infolist():
            if info.is_dir():
                continue
            violations.extend(
                _check_member(f"{label}!{info.filename}", pack.read(info))
            )
    return violations


def _check_member(label: str, data: bytes) -> list[str]:
    violations = check_entry(label, data[:HEADER_PROBE_BYTES], len(data))
    if label.lower().endswith(PACK_EXTENSIONS):
        violations.extend(check_pack_bytes(data, label))
    return violations


def _iter_tar(path: Path) -> Iterator[tuple[str, bytes]]:
    with tarfile.open(path, "r:*") as archive:
        for member in archive.getmembers():
            extracted = archive.extractfile(member) if member.isfile() else None
            if extracted is not None:
                yield member.name, extracted.read()


def _iter_zip(path: Path) -> Iterator[tuple[str, bytes]]:
    with zipfile.ZipFile(path) as archive:
        for info in archive.infolist():
            if not info.is_dir():
                yield info.filename, archive.read(info)


def verify_archive(path: Path) -> list[str]:
    """Inspect a release archive (.zip, .pk4, .tar.gz, .tgz) member by member."""
    lower = path.name.lower()
    if lower.endswith((".tar.gz", ".tgz")):
        members = _iter_tar(path)
    elif lower.endswith(PACK_EXTENSIONS):
        members = _iter_zip(path)
    else:
        raise ValueError(f"Unsupported archive format: {path}")
    violations = check_entry(path.name, b"", 0)
    for name, data in members:
        violations.extend(_check_member(f"{path.name}:{name}", data))
    return violations


def verify_directory(root: Path) -> list[str]:
    """Inspect every regular file under a directory such as `web/` or a staged `/public` root."""
    violations: list[str] = []
    for entry in sorted(root.rglob("*")):
        if not entry.is_file():
            continue
        label = f"{root.name}/{entry.relative_to(root).as_posix()}"
        if entry.suffix.lower() in PACK_EXTENSIONS:
            violations.extend(_check_member(label, entry.read_bytes()))
            continue
        with entry.open("rb") as handle:
            header = handle.read(HEADER_PROBE_BYTES)
        violations.extend(check_entry(label, header, entry.stat().st_size))
    return violations


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "targets",
        nargs="+",
        type=Path,
        help="Directories or release archives to inspect",
    )
    args = parser.parse_args(argv)
    violations: list[str] = []
    for target in args.targets:
        try:
            violations.extend(
                verify_directory(target) if target.is_dir() else verify_archive(target)
            )
        except (OSError, ValueError, tarfile.TarError, zipfile.BadZipFile) as error:
            print(f"{target}: {error}", file=sys.stderr)
            return 1
    if violations:
        print("Forbidden retail or user-private assets found:", file=sys.stderr)
        for item in violations:
            print(f"  - {item}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
