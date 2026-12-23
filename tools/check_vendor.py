#!/usr/bin/env python3
"""Verify vendored third-party files offline against vendor.toml."""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tomllib
from collections.abc import Sequence
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_MANIFEST = Path("third_party/vendor.toml")
HASH_RE = re.compile(r"^[0-9a-f]{64}$")
REPRODUCE_TREE = "git ls-files -z | xargs -0 sha256sum | sha256sum"


class VendorError(Exception):
    """A manifest or vendored-tree integrity failure."""


@dataclass
class EntryResult:
    name: str
    verified: list[str] = field(default_factory=list)
    unverified: list[str] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)


@dataclass
class Report:
    entries: list[EntryResult] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)

    @property
    def failed(self) -> bool:
        return bool(self.errors) or any(entry.errors for entry in self.entries)


def sha256_file(path: Path) -> str:
    with path.open("rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def sha256sum_line(digest: str, name: str) -> str:
    """Render one GNU sha256sum output line, including filename escaping."""
    if any(char in name for char in ("\\", "\n", "\r")):
        rendered = name.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r")
        return f"\\{digest}  {rendered}\n"
    return f"{digest}  {name}\n"


def tree_sha256(path: Path, tracked_files: Sequence[str]) -> str:
    """Hash git ls-files -z | xargs -0 sha256sum | sha256sum output for a tree."""
    if not tracked_files:
        raise VendorError("no tracked files to hash")
    stream = hashlib.sha256()
    for name in tracked_files:
        candidate = path / name
        if candidate.is_symlink() or not candidate.is_file():
            raise VendorError(f"tracked file missing or not a regular file: {name}")
        line = sha256sum_line(sha256_file(candidate), name)
        stream.update(line.encode("utf-8", "surrogateescape"))
    return stream.hexdigest()


def git_tracked_files(path: Path) -> list[str]:
    try:
        proc = subprocess.run(
            ["git", "ls-files", "-z"],
            cwd=path,
            capture_output=True,
            check=False,
        )
    except OSError as exc:
        raise VendorError(f"cannot run git ls-files: {exc}") from exc
    if proc.returncode != 0:
        detail = (
            proc.stderr.decode("utf-8", "replace").strip()
            or f"exit status {proc.returncode}"
        )
        raise VendorError(f"git ls-files failed in {path}: {detail}")
    return [os.fsdecode(item) for item in proc.stdout.split(b"\0") if item]


def _optional_string(entry: dict[str, Any], key: str, name: str) -> str | None:
    if key not in entry:
        return None
    value = entry[key]
    if not isinstance(value, str) or not value.strip():
        raise VendorError(f"{name}: {key} must be a non-empty string")
    return value


def _optional_hash(entry: dict[str, Any], key: str, name: str) -> str | None:
    if key not in entry:
        return None
    value = entry[key]
    if not isinstance(value, str) or HASH_RE.fullmatch(value) is None:
        raise VendorError(f"{name}: {key} must be 64 lowercase hex characters")
    return value


def _resolve_relative(root: Path, raw: str, key: str, name: str) -> Path:
    if "\x00" in raw or "\\" in raw:
        raise VendorError(f"{name}: {key} contains an invalid path: {raw!r}")
    pure = PurePosixPath(raw)
    if pure.is_absolute() or ".." in pure.parts:
        raise VendorError(f"{name}: {key} escapes root: {raw!r}")
    candidate = (root / Path(*pure.parts)).resolve()
    if not candidate.is_relative_to(root):
        raise VendorError(f"{name}: {key} escapes root: {raw!r}")
    return candidate


def _check_notice(root: Path, entry: dict[str, Any], name: str) -> str:
    notice_value = _optional_string(entry, "notice", name)
    if notice_value is None:
        raise VendorError(f"{name}: missing notice")
    notice_path = _resolve_relative(root, notice_value, "notice", name)
    if not notice_path.is_file():
        raise VendorError(f"{name}: notice file missing: {notice_value}")
    try:
        content = notice_path.read_bytes()
    except OSError as exc:
        raise VendorError(f"{name}: cannot read notice {notice_value}: {exc}") from exc
    if not content.strip():
        raise VendorError(f"{name}: notice file is empty: {notice_value}")
    return notice_value


def _check_file(
    result: EntryResult, path: Path, label: str, expected: str, key: str = "sha256"
) -> None:
    if path.is_symlink() or not path.is_file():
        raise VendorError(f"missing regular file {label}")
    actual = sha256_file(path)
    if actual != expected:
        raise VendorError(
            f"{key} mismatch for {label}: expected {expected}, got {actual}"
        )
    result.verified.append(f"{key} {expected} ({label})")


def _check_directory_source(
    result: EntryResult,
    path: Path,
    label: str,
    tree: str | None,
    digest: str | None,
    member: str | None,
) -> None:
    tracked = git_tracked_files(path)
    if not tracked:
        raise VendorError(f"no git-tracked files under {label}")
    if len(tracked) > 1 and not tree:
        raise VendorError(
            f"multi-file vendor ({len(tracked)} tracked files) requires tree_sha256"
        )
    if not (tree or digest):
        raise VendorError("no local hash (declare sha256 or tree_sha256)")
    if tree:
        actual = tree_sha256(path, tracked)
        if actual != tree:
            raise VendorError(
                f"tree_sha256 mismatch: expected {tree}, got {actual}; "
                f"reproduce: (cd {label} && {REPRODUCE_TREE})"
            )
        result.verified.append(f"tree_sha256 {tree} ({len(tracked)} tracked)")
    if digest:
        if not member and len(tracked) != 1:
            raise VendorError("sha256 needs an explicit file for a multi-file package")
        target = member or tracked[0]
        if target not in tracked:
            raise VendorError(f"untracked file {target!r}")
        _check_file(result, path / target, f"{label}/{target}", digest)


def _check_source(result: EntryResult, root: Path, entry: dict[str, Any]) -> None:
    name = result.name
    label = _optional_string(entry, "path", name)
    if not label:
        raise VendorError("missing path")
    path = _resolve_relative(root, label, "path", name)
    tree = _optional_hash(entry, "tree_sha256", name)
    digest = _optional_hash(entry, "sha256", name)
    member = _optional_string(entry, "file", name)
    if member and (not digest or not path.is_dir()):
        raise VendorError("file requires a directory path and sha256")
    if path.is_file():
        if tree or not digest:
            raise VendorError("single-file vendor requires sha256 only")
        _check_file(result, path, label, digest)
        return
    if not path.is_dir():
        raise VendorError(f"vendored path missing: {label}")
    _check_directory_source(result, path, label, tree, digest, member)


def _check_archive(
    result: EntryResult, entry: dict[str, Any], archives: Path | None
) -> None:
    expected = _optional_hash(entry, "archive_sha256", result.name)
    source = _optional_string(entry, "archive_url", result.name)
    if not expected:
        if source:
            raise VendorError("archive_url requires archive_sha256")
        return
    if archives is None:
        result.unverified.append(f"archive_sha256 {expected} (no --archives directory)")
        return
    filename = f"{result.name}.tar.gz"
    if not re.fullmatch(r"[A-Za-z0-9_+-]+", result.name):
        raise VendorError("invalid archive name")
    _check_file(result, archives / filename, filename, expected, "archive_sha256")


def _verify_entry(
    root: Path, name: str, entry: dict[str, Any], archives: Path | None
) -> EntryResult:
    result = EntryResult(name=name)
    try:
        if not _optional_string(entry, "version", name):
            raise VendorError("missing version")
        license_name = _optional_string(entry, "license", name)
        if not license_name:
            raise VendorError("missing license")
        notice = _check_notice(root, entry, name)
        _check_source(result, root, entry)
        _check_archive(result, entry, archives)
        result.verified.append(f"license {license_name}, notice {notice}")
    except (VendorError, OSError) as exc:
        result.errors.append(f"{name}: {str(exc).removeprefix(name + ': ')}")
    return result


def load_manifest(manifest_path: Path) -> dict[str, dict[str, Any]]:
    try:
        text = manifest_path.read_text(encoding="utf-8")
    except OSError as exc:
        raise VendorError(f"cannot read manifest {manifest_path}: {exc}") from exc
    try:
        data = tomllib.loads(text)
    except tomllib.TOMLDecodeError as exc:
        raise VendorError(f"invalid manifest {manifest_path}: {exc}") from exc
    if not data:
        raise VendorError(f"manifest has no vendor entries: {manifest_path}")
    entries: dict[str, dict[str, Any]] = {}
    for name, value in data.items():
        if not isinstance(value, dict):
            raise VendorError(f"{name}: vendor entry must be a TOML table")
        entries[name] = value
    return entries


def verify_vendor(
    root: Path, manifest_path: Path, archives: Path | None = None
) -> Report:
    report = Report()
    root = root.resolve()
    try:
        entries = load_manifest(manifest_path)
    except VendorError as exc:
        report.errors.append(str(exc))
        return report
    for name in sorted(entries):
        report.entries.append(_verify_entry(root, name, entries[name], archives))
    return report


def format_report(report: Report) -> str:
    lines: list[str] = []
    for error in report.errors:
        lines.append(f"FAIL        {error}")
    for entry in report.entries:
        for item in entry.verified:
            lines.append(f"LOCAL       {entry.name}: {item}")
        for item in entry.unverified:
            lines.append(f"UNVERIFIED  {entry.name}: {item}")
        for error in entry.errors:
            lines.append(f"FAIL        {error}")
    local_count = sum(len(entry.verified) for entry in report.entries)
    unverified_count = sum(len(entry.unverified) for entry in report.entries)
    failure_count = len(report.errors) + sum(
        len(entry.errors) for entry in report.entries
    )
    lines.append(
        f"summary: {len(report.entries)} entries, {local_count} local checks passed, "
        f"{unverified_count} unverified offline hash(es), {failure_count} failure(s)"
    )
    return "\n".join(lines)


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=ROOT,
        help="repository root (default: parent of tools/)",
    )
    parser.add_argument(
        "--manifest",
        type=Path,
        default=None,
        help="vendor manifest (default: <root>/third_party/vendor.toml)",
    )
    parser.add_argument(
        "--archives",
        type=Path,
        help="also require <name>.tar.gz for each archive_sha256",
    )
    args = parser.parse_args(argv)
    root = args.root.resolve()
    manifest = args.manifest or root / DEFAULT_MANIFEST
    report = verify_vendor(root, manifest, args.archives)
    print(format_report(report), file=sys.stderr if report.failed else sys.stdout)
    return 1 if report.failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
