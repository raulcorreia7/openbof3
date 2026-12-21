"""Source directory collection and cross-reference validation."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import tomllib

from .formats import (
    normalize_text_bytes,
    validate_ktx2,
    validate_luau,
    validate_ogg,
    validate_png,
    validate_wav,
)
from .model import (
    ALREADY_COMPRESSED_EXTS,
    BUILTIN_SCHEMAS,
    IGNORED_NAMES,
    TEXT_NORMALIZE_EXTS,
    CookedEntry,
    CookError,
    ValidationResult,
    sha256_hex,
)
from .schema import parse_and_validate_manifest, validate_data_toml


def classify_entry(rel_path: str) -> str:
    if rel_path == "pack.toml":
        return "manifest"
    if rel_path.startswith("data/") and rel_path.endswith(".toml"):
        return "data"
    if rel_path.startswith("locales/") and rel_path.endswith(".toml"):
        return "locale"
    if rel_path.endswith(".luau"):
        return "script"
    if rel_path.endswith((".png", ".ktx2", ".jpg", ".jpeg")):
        return "texture"
    if rel_path.endswith((".wav", ".ogg", ".flac")):
        return "audio"
    return "asset"


def validate_source_dir(
    source_dir: Path, *, strict_refs: bool = False
) -> ValidationResult:
    root = source_dir.resolve()
    if not root.is_dir():
        raise CookError(f"source path is not a directory: {source_dir}")

    errors: list[str] = []
    warnings: list[str] = []

    manifest_path: Path | None = None
    if (root / "pack.toml").is_file():
        manifest_path = root / "pack.toml"
    elif (root / "mod.toml").is_file():
        manifest_path = root / "mod.toml"
    else:
        raise CookError(f"{source_dir}: missing required pack.toml (or mod.toml)")

    # Collect all source files deterministically, rejecting symlinks escaping root and case collisions.
    collected: list[tuple[str, Path]] = []
    canonical_seen: dict[str, str] = {}

    for path in sorted(root.rglob("*")):
        if any(part in IGNORED_NAMES for part in path.relative_to(root).parts):
            continue
        if path.is_symlink():
            target = path.resolve()
            try:
                target.relative_to(root)
            except ValueError:
                errors.append(
                    f"{path.relative_to(root).as_posix()}: symlink escapes mod root"
                )
                continue
        if path.is_dir():
            continue
        if not path.is_file():
            continue

        rel = path.relative_to(root).as_posix()
        if rel == "mod.toml" and manifest_path == path:
            rel = "pack.toml"
        if rel == "cook_manifest.json":
            warnings.append("ignoring source cook_manifest.json (regenerated on cook)")
            continue
        if ".." in rel.split("/"):
            errors.append(f"{rel}: path traversal segment disallowed")
            continue

        low = rel.lower()
        if low in canonical_seen:
            errors.append(
                f"{rel}: case-insensitive path collision with '{canonical_seen[low]}'"
            )
            continue
        canonical_seen[low] = rel
        collected.append((rel, path))

    collected.sort(key=lambda pair: pair[0])

    pack_meta: dict[str, Any] = {}
    entries: list[CookedEntry] = []
    seen_prototypes: dict[str, dict[str, dict[str, Any]]] = {}

    for rel, fs_path in collected:
        raw = fs_path.read_bytes()
        ext = fs_path.suffix.lower()
        kind = classify_entry(rel)
        compression = "store" if ext in ALREADY_COMPRESSED_EXTS else "deflate"
        payload = raw
        meta: dict[str, Any] = {}

        try:
            if ext in TEXT_NORMALIZE_EXTS:
                payload, text = normalize_text_bytes(raw, rel)
            else:
                text = ""

            if rel == "pack.toml":
                pack_meta = parse_and_validate_manifest(text, rel)
            elif kind == "data":
                meta = validate_data_toml(text, rel, seen_prototypes, errors)
            elif kind == "locale":
                try:
                    tomllib.loads(text)
                except tomllib.TOMLDecodeError as exc:
                    raise CookError(f"{rel}: locale TOML error: {exc}") from exc
            elif ext == ".png":
                meta = validate_png(raw, rel)
            elif ext == ".ktx2":
                meta = validate_ktx2(raw, rel)
            elif ext == ".wav":
                meta = validate_wav(raw, rel)
            elif ext == ".ogg":
                meta = validate_ogg(raw, rel)
            elif ext == ".luau":
                meta = validate_luau(text, rel)
            elif ext == ".json":
                try:
                    json.loads(text)
                except json.JSONDecodeError as exc:
                    raise CookError(f"{rel}: invalid JSON: {exc}") from exc
        except CookError as exc:
            errors.append(str(exc))
            continue

        entries.append(
            CookedEntry(
                path=rel,
                kind=kind,
                payload=payload,
                compression=compression,
                sha256=sha256_hex(payload),
                meta=meta,
            )
        )

    # Cross-reference validation within pack (enforced when strict_refs=True or pack has zero external dependencies).
    check_refs = strict_refs or (
        bool(pack_meta)
        and not pack_meta.get("dependencies")
        and pack_meta.get("type") == "base"
    )
    if check_refs:
        for cat, items in seen_prototypes.items():
            schema = BUILTIN_SCHEMAS.get(cat, {})
            for pid, fields in items.items():
                for fname, spec in schema.items():
                    ref_cat = spec[4]
                    if not ref_cat or fname not in fields:
                        continue
                    val = fields[fname]
                    targets = val if isinstance(val, list) else [val]
                    known = seen_prototypes.get(ref_cat, {})
                    for target in targets:
                        if isinstance(target, str) and target not in known:
                            errors.append(
                                f"[{cat}:{pid}.{fname}]: unresolved reference '{ref_cat}:{target}'"
                            )

    prototype_counts = {
        cat: len(items) for cat, items in sorted(seen_prototypes.items())
    }
    return ValidationResult(
        pack_meta=pack_meta,
        entries=entries,
        prototype_counts=prototype_counts,
        errors=errors,
        warnings=warnings,
    )
