"""Archive verification, inspection and safe extraction."""

from __future__ import annotations

import json
import zipfile
from pathlib import Path
from typing import Any

from .model import COOK_FORMAT_VERSION, CookError, compute_pack_digest, sha256_hex
from .schema import parse_and_validate_manifest


def _validate_zip_entries(zf: zipfile.ZipFile, pk4_path: Path) -> list[str]:
    bad = zf.testzip()
    if bad is not None:
        raise CookError(f"{pk4_path}: CRC mismatch in entry '{bad}'")
    infos = zf.infolist()
    names = [info.filename for info in infos]
    if len(names) != len(set(names)):
        raise CookError(f"{pk4_path}: duplicate archive entries detected")
    for info in infos:
        if info.flag_bits & 0x1:
            raise CookError(f"{pk4_path}: encrypted entry '{info.filename}' disallowed")
        if info.filename.startswith("/") or ".." in info.filename.split("/"):
            raise CookError(f"{pk4_path}: unsafe archive path '{info.filename}'")
    return names


def _load_cook_manifest(
    zf: zipfile.ZipFile, pk4_path: Path, names: list[str]
) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    if "cook_manifest.json" not in names:
        raise CookError(f"{pk4_path}: missing cook_manifest.json")
    try:
        manifest = json.loads(zf.read("cook_manifest.json").decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise CookError(f"{pk4_path}: invalid cook_manifest.json: {exc}") from exc
    if manifest.get("format_version") != COOK_FORMAT_VERSION:
        raise CookError(
            f"{pk4_path}: unsupported cook_manifest format_version {manifest.get('format_version')}"
        )
    manifest_entries = manifest.get("entries")
    if not isinstance(manifest_entries, list):
        raise CookError(f"{pk4_path}: cook_manifest.json missing 'entries' list")
    return manifest, manifest_entries


def _verify_entry_hashes(
    zf: zipfile.ZipFile,
    pk4_path: Path,
    names: list[str],
    manifest_entries: list[dict[str, Any]],
) -> dict[str, dict[str, Any]]:
    expected_by_path: dict[str, dict[str, Any]] = {}
    for entry in manifest_entries:
        path = entry.get("path")
        if not isinstance(path, str) or path in expected_by_path:
            raise CookError(f"{pk4_path}: invalid or duplicate manifest entry '{path}'")
        expected_by_path[path] = entry

    actual_paths = {
        n for n in names if n != "cook_manifest.json" and not n.endswith("/")
    }
    expected_paths = set(expected_by_path.keys())
    if actual_paths != expected_paths:
        missing = sorted(expected_paths - actual_paths)
        extra = sorted(actual_paths - expected_paths)
        raise CookError(
            f"{pk4_path}: manifest entry mismatch (missing={missing}, extra={extra})"
        )

    for path in sorted(expected_paths):
        data = zf.read(path)
        exp = expected_by_path[path]
        if len(data) != exp.get("size"):
            raise CookError(
                f"{pk4_path}: size mismatch for '{path}' (expected {exp.get('size')}, got {len(data)})"
            )
        digest = sha256_hex(data)
        if digest != exp.get("sha256"):
            raise CookError(
                f"{pk4_path}: SHA-256 mismatch for '{path}' (expected {exp.get('sha256')}, got {digest})"
            )
    return expected_by_path


def verify_pack(pk4_path: Path) -> dict[str, Any]:
    if not pk4_path.is_file():
        raise CookError(f".pk4 archive not found: {pk4_path}")
    try:
        zf = zipfile.ZipFile(pk4_path, mode="r")
    except zipfile.BadZipFile as exc:
        raise CookError(f"{pk4_path}: corrupt zip archive: {exc}") from exc

    with zf:
        names = _validate_zip_entries(zf, pk4_path)
        manifest, manifest_entries = _load_cook_manifest(zf, pk4_path, names)
        expected_by_path = _verify_entry_hashes(zf, pk4_path, names, manifest_entries)

        expected_pack_sha = compute_pack_digest(manifest_entries)
        if manifest.get("pack_sha256") != expected_pack_sha:
            raise CookError(
                f"{pk4_path}: pack_sha256 mismatch (expected {expected_pack_sha}, got {manifest.get('pack_sha256')})"
            )
        if "pack.toml" not in expected_by_path:
            raise CookError(f"{pk4_path}: missing pack.toml")
        parse_and_validate_manifest(zf.read("pack.toml").decode("utf-8"), "pack.toml")
        return manifest


def inspect_pack(pk4_path: Path) -> dict[str, Any]:
    manifest = verify_pack(pk4_path)
    total_raw = 0
    total_comp = 0
    with zipfile.ZipFile(pk4_path, mode="r") as zf:
        for info in zf.infolist():
            total_raw += info.file_size
            total_comp += info.compress_size
    return {
        "archive": str(pk4_path),
        "compressed_bytes": total_comp,
        "entry_count": len(manifest["entries"]),
        "pack": manifest["pack"],
        "pack_sha256": manifest["pack_sha256"],
        "prototype_counts": manifest.get("prototype_counts", {}),
        "uncompressed_bytes": total_raw,
    }


def extract_pack(
    pk4_path: Path, dest_dir: Path, *, verify: bool = True
) -> dict[str, Any]:
    manifest = verify_pack(pk4_path) if verify else {}
    dest_root = dest_dir.resolve()
    dest_root.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(pk4_path, mode="r") as zf:
        for info in zf.infolist():
            if info.filename == "cook_manifest.json" or info.filename.endswith("/"):
                continue
            if info.filename.startswith("/") or ".." in info.filename.split("/"):
                raise CookError(f"blocked unsafe path in archive: {info.filename}")
            target = (dest_root / info.filename).resolve()
            try:
                target.relative_to(dest_root)
            except ValueError as exc:
                raise CookError(
                    f"blocked zip-slip extraction path: {info.filename}"
                ) from exc
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(zf.read(info.filename))

    return manifest
