#!/usr/bin/env python3
"""Migrate OpenBOF Pack v1 manifests (pack.toml and cook_manifest.json) to Pack v2."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
import tempfile
import tomllib
from pathlib import Path
from typing import Any

PACK_FORMAT_VERSION = 2
CAPABILITY_RE = re.compile(r"^[a-z0-9_.-]+$")
SHA256_HEX_RE = re.compile(r"^[0-9a-f]{64}$")
DIGEST_PREFIX = "sha256:"
TABLE_HEADER_RE = re.compile(r"^\s*\[[^\]]+\]\s*(?:#.*)?$")
PACK_HEADER_RE = re.compile(r"^\s*\[pack\]\s*(?:#.*)?$")


def _is_exact_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _validate_capabilities(capabilities: list[str]) -> list[str]:
    seen: set[str] = set()
    cleaned: list[str] = []
    for raw in capabilities:
        cap = raw.strip()
        if not cap or not CAPABILITY_RE.match(cap):
            raise ValueError(f"invalid capability identifier '{raw}'")
        if cap in seen:
            raise ValueError(f"duplicate capability identifier '{cap}'")
        seen.add(cap)
        cleaned.append(cap)
    return cleaned


def _should_exclude(rel: Path) -> bool:
    if rel.as_posix() == "pack.toml":
        return True
    if rel.name.endswith(".bak"):
        return True
    return ".git" in rel.parts


def compute_content_digest(
    pack_dir: Path, overrides: dict[str, bytes] | None = None
) -> str:
    """Compute a deterministic sha256: digest over sorted relative paths and file contents."""
    digest = hashlib.sha256()
    override_map = overrides or {}
    files: list[tuple[str, Path]] = []
    for path in pack_dir.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(pack_dir)
        if _should_exclude(rel):
            continue
        files.append((rel.as_posix(), path))
    files.sort(key=lambda item: item[0])

    for rel_posix, path in files:
        data = (
            override_map[rel_posix] if rel_posix in override_map else path.read_bytes()
        )
        digest.update(rel_posix.encode("utf-8"))
        digest.update(b"\0")
        digest.update(str(len(data)).encode("ascii"))
        digest.update(b"\0")
        digest.update(data)
        digest.update(b"\0")
    return f"{DIGEST_PREFIX}{digest.hexdigest()}"


def _format_toml_value(value: int | str | list[str]) -> str:
    if isinstance(value, int):
        return str(value)
    if isinstance(value, str):
        return json.dumps(value)
    return "[" + ", ".join(json.dumps(item) for item in value) + "]"


def _find_section_bounds(lines: list[str]) -> tuple[int, int, bool]:
    """Return [start, end) line indices for [pack] body, or root table before first header."""
    for idx, line in enumerate(lines):
        if PACK_HEADER_RE.match(line):
            end = len(lines)
            for j in range(idx + 1, len(lines)):
                if TABLE_HEADER_RE.match(lines[j]):
                    end = j
                    break
            return idx + 1, end, True

    end = len(lines)
    for idx, line in enumerate(lines):
        if TABLE_HEADER_RE.match(line):
            end = idx
            break
    return 0, end, False


def _strip_root_format_version(
    lines: list[str], start: int, end: int
) -> tuple[list[str], int, int]:
    first_header = next(
        (i for i, line in enumerate(lines) if TABLE_HEADER_RE.match(line)),
        len(lines),
    )
    new_lines: list[str] = []
    removed = 0
    for i, line in enumerate(lines):
        if i < first_header and re.match(r"^\s*format_version\s*=", line):
            removed += 1
            continue
        new_lines.append(line)
    return new_lines, start - removed, end - removed


def _apply_section_updates(
    lines: list[str],
    start: int,
    end: int,
    updates: dict[str, int | str | list[str]],
    newline: str,
) -> None:
    key_pattern = {key: re.compile(rf"^\s*{re.escape(key)}\s*=") for key in updates}
    seen_keys: set[str] = set()
    for i in range(start, end):
        for key, pattern in key_pattern.items():
            if pattern.match(lines[i]):
                lines[i] = f"{key} = {_format_toml_value(updates[key])}{newline}"
                seen_keys.add(key)
                break
    insert_lines = [
        f"{key} = {_format_toml_value(val)}{newline}"
        for key, val in updates.items()
        if key not in seen_keys
    ]
    if insert_lines:
        insert_at = end
        # Keep trailing blank lines after the section intact.
        while insert_at > start and lines[insert_at - 1].strip() == "":
            insert_at -= 1
        lines[insert_at:insert_at] = insert_lines


def _verify_pack_toml_roundtrip(
    result: str, content_digest: str, capabilities: list[str] | None
) -> None:
    roundtrip = tomllib.loads(result)
    section = roundtrip.get("pack", roundtrip)
    if section.get("format_version") != PACK_FORMAT_VERSION:
        raise ValueError("failed to update format_version in pack.toml")
    if section.get("content_digest") != content_digest:
        raise ValueError("failed to update content_digest in pack.toml")
    if capabilities is not None and section.get("capabilities") != capabilities:
        raise ValueError("failed to update capabilities in pack.toml")


def update_pack_toml(
    text: str,
    *,
    content_digest: str,
    capabilities: list[str] | None,
) -> str:
    """Update pack.toml to format_version = 2 while preserving existing tables and comments."""
    parsed = tomllib.loads(text)
    if not isinstance(parsed, dict):
        raise TypeError("pack.toml root must be a TOML table")

    lines = text.splitlines(keepends=True)
    newline = "\n"
    if lines and not lines[-1].endswith("\n"):
        lines[-1] += newline

    start, end, has_pack_table = _find_section_bounds(lines)
    updates: dict[str, int | str | list[str]] = {
        "format_version": PACK_FORMAT_VERSION,
        "content_digest": content_digest,
    }
    if capabilities is not None:
        updates["capabilities"] = capabilities

    # Remove any conflicting root-level format_version when [pack] holds it.
    if has_pack_table:
        lines, start, end = _strip_root_format_version(lines, start, end)

    _apply_section_updates(lines, start, end, updates, newline)
    result = "".join(lines)
    _verify_pack_toml_roundtrip(result, content_digest, capabilities)
    return result


def _validate_cook_entries(entries: Any) -> list[str]:
    errors: list[str] = []
    if isinstance(entries, list):
        for idx, item in enumerate(entries):
            if not isinstance(item, dict):
                errors.append(f"cook_manifest.json entries[{idx}] must be an object")
                continue
            if "sha256" in item and (
                not isinstance(item["sha256"], str)
                or not SHA256_HEX_RE.match(item["sha256"])
            ):
                errors.append(f"cook_manifest.json entries[{idx}] has invalid sha256")
    elif isinstance(entries, dict):
        for key, value in entries.items():
            if isinstance(value, str):
                if not SHA256_HEX_RE.match(value):
                    errors.append(
                        f"cook_manifest.json entries['{key}'] has invalid sha256"
                    )
            elif isinstance(value, dict):
                if "sha256" in value and (
                    not isinstance(value["sha256"], str)
                    or not SHA256_HEX_RE.match(value["sha256"])
                ):
                    errors.append(
                        f"cook_manifest.json entries['{key}'] has invalid sha256"
                    )
            else:
                errors.append(
                    f"cook_manifest.json entries['{key}'] must be a string or object"
                )
    else:
        errors.append("cook_manifest.json 'entries' must be an object or array")
    return errors


def _prepare_cook_manifest(path: Path) -> tuple[bytes, bool] | None:
    if not path.is_file():
        return None
    raw = path.read_bytes()
    data = json.loads(raw.decode("utf-8"))
    if not isinstance(data, dict):
        raise TypeError("cook_manifest.json root must be a JSON object")
    version = data.get("format_version")
    if not _is_exact_int(version) or version not in (1, 2):
        raise ValueError(
            f"unsupported cook_manifest.json format_version {version!r}; expected 1 or 2"
        )
    if version == 2:
        if "entries" in data:
            errs = _validate_cook_entries(data["entries"])
            if errs:
                raise ValueError("; ".join(errs))
        return raw, False
    data["format_version"] = PACK_FORMAT_VERSION
    if "entries" in data:
        errs = _validate_cook_entries(data["entries"])
        if errs:
            raise ValueError("; ".join(errs))
    migrated = (json.dumps(data, indent=2, sort_keys=True) + "\n").encode("utf-8")
    return migrated, True


def _atomic_write(path: Path, data: bytes) -> None:
    fd, tmp_name = tempfile.mkstemp(
        dir=path.parent, prefix=f".{path.name}.", suffix=".tmp"
    )
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_path, path)
    except BaseException:
        tmp_path.unlink(missing_ok=True)
        raise


def _backup_and_replace(path: Path, new_data: bytes) -> None:
    backup = path.with_name(f"{path.name}.bak")
    _atomic_write(backup, path.read_bytes())
    _atomic_write(path, new_data)


def _validate_manifest_fields(section: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    version = section.get("format_version")
    if not _is_exact_int(version) or version != PACK_FORMAT_VERSION:
        errors.append(f"pack.toml format_version must be integer {PACK_FORMAT_VERSION}")
    for required in ("id", "version"):
        val = section.get(required)
        if not isinstance(val, str) or not val:
            errors.append(f"pack.toml missing non-empty string '{required}'")
    if not isinstance(
        section.get("sdk_api_version") or section.get("requires_sdk"), str
    ):
        errors.append("pack.toml missing 'sdk_api_version' or 'requires_sdk'")
    if not isinstance(section.get("kind") or section.get("type"), str):
        errors.append("pack.toml missing 'kind' or 'type'")
    if "capabilities" in section:
        caps = section["capabilities"]
        if not isinstance(caps, list) or not all(isinstance(c, str) for c in caps):
            errors.append("pack.toml 'capabilities' must be an array of strings")
        else:
            try:
                _validate_capabilities(caps)
            except ValueError as exc:
                errors.append(str(exc))
    return errors


def _validate_content_digest(pack_dir: Path, section: dict[str, Any]) -> list[str]:
    digest = section.get("content_digest")
    if (
        not isinstance(digest, str)
        or not digest.startswith(DIGEST_PREFIX)
        or not SHA256_HEX_RE.match(digest[len(DIGEST_PREFIX) :])
    ):
        return [
            "pack.toml 'content_digest' must be 'sha256:' followed by 64 lowercase hex chars"
        ]
    expected = compute_content_digest(pack_dir)
    if digest != expected:
        return [f"content_digest mismatch: manifest has {digest}, computed {expected}"]
    return []


def _validate_cook_manifest_file(pack_dir: Path) -> list[str]:
    cook_path = pack_dir / "cook_manifest.json"
    if not cook_path.is_file():
        return []
    try:
        cook = json.loads(cook_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        return [f"invalid cook_manifest.json: {exc}"]
    if not isinstance(cook, dict):
        return ["cook_manifest.json root must be a JSON object"]
    errors: list[str] = []
    cook_ver = cook.get("format_version")
    if not _is_exact_int(cook_ver) or cook_ver != PACK_FORMAT_VERSION:
        errors.append(
            f"cook_manifest.json format_version must be integer {PACK_FORMAT_VERSION}"
        )
    if "entries" in cook:
        errors.extend(_validate_cook_entries(cook["entries"]))
    return errors


def validate_pack(pack_dir: Path) -> list[str]:
    """Validate a Pack v2 directory and return a list of errors (empty if valid)."""
    manifest_path = pack_dir / "pack.toml"
    if not manifest_path.is_file():
        return [f"missing pack.toml in {pack_dir}"]
    try:
        root = tomllib.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
        return [f"invalid pack.toml: {exc}"]

    section = root["pack"] if isinstance(root.get("pack"), dict) else root
    return (
        _validate_manifest_fields(section)
        + _validate_content_digest(pack_dir, section)
        + _validate_cook_manifest_file(pack_dir)
    )


def _parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--pack-dir",
        type=Path,
        required=True,
        help="pack directory containing pack.toml",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="print planned changes without modifying files",
    )
    parser.add_argument(
        "--validate",
        action="store_true",
        help="validate a Pack v2 directory without modifying files",
    )
    parser.add_argument(
        "--capabilities",
        type=str,
        default=None,
        help="comma-separated list of capability identifiers to write into pack.toml",
    )
    return parser.parse_args(argv)


def _compute_migration_outputs(
    pack_dir: Path, manifest_path: Path, raw_capabilities: str | None
) -> tuple[str, str, str, Path, tuple[bytes, bool] | None]:
    capabilities: list[str] | None = None
    if raw_capabilities is not None:
        raw_caps = [item for item in raw_capabilities.split(",") if item != ""]
        capabilities = _validate_capabilities(raw_caps)

    cook_path = pack_dir / "cook_manifest.json"
    cook_result = _prepare_cook_manifest(cook_path)
    overrides: dict[str, bytes] = {}
    if cook_result is not None and cook_result[1]:
        overrides["cook_manifest.json"] = cook_result[0]

    content_digest = compute_content_digest(pack_dir, overrides=overrides)
    orig_toml = manifest_path.read_text(encoding="utf-8")
    new_toml = update_pack_toml(
        orig_toml,
        content_digest=content_digest,
        capabilities=capabilities,
    )
    return content_digest, orig_toml, new_toml, cook_path, cook_result


def _apply_migration(
    args: argparse.Namespace,
    pack_dir: Path,
    manifest_path: Path,
    content_digest: str,
    orig_toml: str,
    new_toml: str,
    cook_path: Path,
    cook_result: tuple[bytes, bool] | None,
) -> int:
    toml_changed = new_toml != orig_toml
    cook_changed = cook_result is not None and cook_result[1]
    if args.dry_run:
        print(f"dry-run: pack_dir={pack_dir}")
        print(f"dry-run: content_digest={content_digest}")
        print(f"dry-run: pack.toml would_change={toml_changed}")
        if cook_result is not None:
            print(f"dry-run: cook_manifest.json would_change={cook_changed}")
        return 0
    if cook_changed and cook_result is not None:
        _backup_and_replace(cook_path, cook_result[0])
    if toml_changed:
        _backup_and_replace(manifest_path, new_toml.encode("utf-8"))
    print(f"migrated: pack_dir={pack_dir} content_digest={content_digest}")
    return 0


def main(argv: list[str] | None = None) -> int:
    args = _parse_args(argv)
    pack_dir = args.pack_dir.resolve()
    if not pack_dir.is_dir():
        print(f"error: pack directory does not exist: {pack_dir}", file=sys.stderr)
        return 1

    if args.validate:
        errors = validate_pack(pack_dir)
        if errors:
            for err in errors:
                print(f"error: {err}", file=sys.stderr)
            return 1
        print(f"valid Pack v2: {pack_dir}")
        return 0

    manifest_path = pack_dir / "pack.toml"
    if not manifest_path.is_file():
        print(f"error: missing pack.toml in {pack_dir}", file=sys.stderr)
        return 1

    try:
        content_digest, orig_toml, new_toml, cook_path, cook_result = (
            _compute_migration_outputs(pack_dir, manifest_path, args.capabilities)
        )
    except (
        OSError,
        TypeError,
        UnicodeDecodeError,
        ValueError,
        json.JSONDecodeError,
        tomllib.TOMLDecodeError,
    ) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    return _apply_migration(
        args,
        pack_dir,
        manifest_path,
        content_digest,
        orig_toml,
        new_toml,
        cook_path,
        cook_result,
    )


if __name__ == "__main__":
    raise SystemExit(main())
