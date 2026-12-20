#!/usr/bin/env python3
"""OpenBOF3 fast, deterministic mod asset validator & .pk4 pack cooker.

Validates plain source mod directories (TOML + PNG + WAV/OGG + Luau) and cooks them into
byte-for-byte deterministic runtime .pk4 ZIP packs with embedded cook_manifest.json and
per-file + aggregate SHA-256 checksums.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import sys
import tempfile
import zipfile
import zlib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import tomllib

COOK_FORMAT_VERSION = 1
DETERMINISTIC_ZIP_DATE = (1980, 1, 1, 0, 0, 0)
DETERMINISTIC_EXTERNAL_ATTR = 0o100644 << 16

VALID_PACK_KINDS = {"base", "dlc", "mod", "total_conversion"}
IDENTIFIER_RE = re.compile(r"^[A-Za-z0-9_.:/-]{1,128}$")
SEMVER_RE = re.compile(r"^(\d+)\.(\d+)(?:\.(\d+))?$")
UNSAFE_REQUIRE_RE = re.compile(r"""require\s*\(\s*["'][^"']*\.\.[^"']*["']\s*\)""")

IGNORED_NAMES = {".DS_Store", "Thumbs.db", ".git", "__pycache__"}
ALREADY_COMPRESSED_EXTS = {
    ".png",
    ".ogg",
    ".jpg",
    ".jpeg",
    ".ktx2",
    ".flac",
    ".webm",
}
TEXT_NORMALIZE_EXTS = {".toml", ".luau", ".json", ".csv", ".txt", ".md", ".slang"}

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
KTX2_SIGNATURE = b"\xabKTX 20\xbb\r\n\x1a\n"
PNG_VALID_DEPTHS: dict[int, set[int]] = {
    0: {1, 2, 4, 8, 16},  # Grayscale
    2: {8, 16},  # RGB
    3: {1, 2, 4, 8},  # Indexed palette
    4: {8, 16},  # Grayscale + Alpha
    6: {8, 16},  # RGBA
}

# Built-in prototype schemas mirroring sdk/modding/PrototypeRegistry.
# Field spec: (type_name, required, min_value, non_empty, ref_category)
FieldSpec = tuple[str, bool, float | None, bool, str | None]

BUILTIN_SCHEMAS: dict[str, dict[str, FieldSpec]] = {
    "item": {
        "name": ("str", True, None, True, None),
        "kind": ("str", False, None, True, None),
        "price": ("int", False, 0.0, False, None),
        "power": ("number", False, None, False, None),
        "max_stack": ("int", False, 1.0, False, None),
        "consumable": ("bool", False, None, False, None),
        "icon": ("str", False, None, True, None),
        "tags": ("str_list", False, None, False, None),
    },
    "skill": {
        "name": ("str", True, None, True, None),
        "ap_cost": ("int", False, 0.0, False, None),
        "power": ("number", False, None, False, None),
        "element": ("str", False, None, True, None),
        "target": ("str", False, None, True, None),
        "tags": ("str_list", False, None, False, None),
    },
    "enemy": {
        "name": ("str", True, None, True, None),
        "hp": ("int", True, 1.0, False, None),
        "ap": ("int", False, 0.0, False, None),
        "attack": ("int", False, 0.0, False, None),
        "defense": ("int", False, 0.0, False, None),
        "agility": ("int", False, 0.0, False, None),
        "exp": ("int", False, 0.0, False, None),
        "gold": ("int", False, 0.0, False, None),
        "skills": ("str_list", False, None, False, "skill"),
        "drops": ("str_list", False, None, False, "item"),
        "sprite": ("str", False, None, True, None),
    },
    "formation": {
        "name": ("str", True, None, True, None),
        "enemies": ("str_list", True, None, True, "enemy"),
        "weight": ("int", False, 1.0, False, None),
        "boss": ("bool", False, None, False, None),
        "bgm": ("str", False, None, True, None),
    },
    "area": {
        "name": ("str", True, None, True, None),
        "map_id": ("str", False, None, True, None),
        "formations": ("str_list", False, None, False, "formation"),
        "encounter_rate": ("number", False, 0.0, False, None),
        "bgm": ("str", False, None, True, None),
        "safe_zone": ("bool", False, None, False, None),
    },
    "quest": {
        "name": ("str", True, None, True, None),
        "stages": ("str_list", False, None, False, None),
        "prerequisites": ("str_list", False, None, False, "quest"),
        "reward_items": ("str_list", False, None, False, "item"),
        "reward_exp": ("int", False, 0.0, False, None),
        "reward_gold": ("int", False, 0.0, False, None),
        "repeatable": ("bool", False, None, False, None),
    },
    "recipe": {
        "name": ("str", True, None, True, None),
        "ingredients": ("str_list", True, None, True, "item"),
        "result": ("str", True, None, True, "item"),
        "result_count": ("int", False, 1.0, False, None),
        "cost": ("int", False, 0.0, False, None),
        "station": ("str", False, None, True, None),
    },
}


class CookError(Exception):
    """Raised when mod source validation or .pk4 cooking/verification fails."""


@dataclass
class CookedEntry:
    path: str
    kind: str
    payload: bytes
    compression: str
    sha256: str
    meta: dict[str, Any] = field(default_factory=dict)

    def to_manifest_dict(self) -> dict[str, Any]:
        return {
            "compression": self.compression,
            "kind": self.kind,
            "meta": self.meta,
            "path": self.path,
            "sha256": self.sha256,
            "size": len(self.payload),
        }


@dataclass
class ValidationResult:
    pack_meta: dict[str, Any]
    entries: list[CookedEntry]
    prototype_counts: dict[str, int]
    errors: list[str]
    warnings: list[str]

    @property
    def ok(self) -> bool:
        return not self.errors


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def compute_pack_digest(entries: list[dict[str, Any]]) -> str:
    h = hashlib.sha256()
    for entry in sorted(entries, key=lambda e: e["path"]):
        h.update(f"{entry['path']}:{entry['sha256']}\n".encode())
    return h.hexdigest()


def is_valid_identifier(value: str) -> bool:
    return bool(IDENTIFIER_RE.match(value)) and ".." not in value


def normalize_text_bytes(raw: bytes, rel_path: str) -> tuple[bytes, str]:
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise CookError(f"{rel_path}: invalid UTF-8 ({exc})") from exc
    if "\x00" in text:
        raise CookError(f"{rel_path}: NUL byte disallowed in text file")
    normalized = text.replace("\r\n", "\n").replace("\r", "\n")
    return normalized.encode("utf-8"), normalized


def parse_and_validate_manifest(text: str, rel_path: str) -> dict[str, Any]:
    try:
        root = tomllib.loads(text)
    except tomllib.TOMLDecodeError as exc:
        raise CookError(f"{rel_path}: TOML syntax error: {exc}") from exc

    section = root.get("pack", root)
    if not isinstance(section, dict):
        raise CookError(f"{rel_path}: [pack] must be a TOML table")

    pack_id = section.get("id")
    if not isinstance(pack_id, str) or not is_valid_identifier(pack_id):
        raise CookError(f"{rel_path}: missing or invalid pack 'id'")

    version = section.get("version")
    if not isinstance(version, str) or not SEMVER_RE.match(version):
        raise CookError(f"{rel_path}: missing or invalid semver 'version'")

    sdk_ver = section.get("sdk_api_version", section.get("requires_sdk"))
    if not isinstance(sdk_ver, str) or not SEMVER_RE.match(sdk_ver):
        raise CookError(
            f"{rel_path}: missing or invalid semver 'requires_sdk' / 'sdk_api_version'"
        )

    pack_type = section.get("kind", section.get("type"))
    if not isinstance(pack_type, str) or pack_type not in VALID_PACK_KINDS:
        raise CookError(
            f"{rel_path}: 'type'/'kind' must be one of {sorted(VALID_PACK_KINDS)}"
        )

    def check_str_array(key: str) -> list[str]:
        val = section.get(key, [])
        if not isinstance(val, list) or any(
            not isinstance(x, str) or not x for x in val
        ):
            raise CookError(
                f"{rel_path}: '{key}' must be an array of non-empty strings"
            )
        return list(val)

    load_after = check_str_array("load_after")
    conflicts = check_str_array("conflicts")
    replaces = check_str_array("replaces")

    deps_raw = section.get("dependencies", root.get("dependencies", {}))
    dependencies: dict[str, str] = {}
    if isinstance(deps_raw, dict):
        for dep_id, dep_ver in sorted(deps_raw.items()):
            if not isinstance(dep_ver, str) or not SEMVER_RE.match(dep_ver):
                raise CookError(
                    f"{rel_path}: dependency '{dep_id}' version must be valid semver"
                )
            dependencies[dep_id] = dep_ver
    elif isinstance(deps_raw, list):
        for entry in deps_raw:
            if not isinstance(entry, dict) or not isinstance(entry.get("id"), str):
                raise CookError(
                    f"{rel_path}: dependency array entries must be tables with 'id'"
                )
            dep_ver = entry.get("min_version", entry.get("version", "0.0.0"))
            if not isinstance(dep_ver, str) or not SEMVER_RE.match(dep_ver):
                raise CookError(f"{rel_path}: invalid dependency version '{dep_ver}'")
            dependencies[entry["id"]] = dep_ver
    else:
        raise CookError(
            f"{rel_path}: 'dependencies' must be a table or array of tables"
        )

    return {
        "conflicts": conflicts,
        "dependencies": dependencies,
        "id": pack_id,
        "load_after": load_after,
        "replaces": replaces,
        "requires_sdk": sdk_ver,
        "type": pack_type,
        "version": version,
    }


def validate_field_value(
    category: str,
    proto_id: str,
    field_name: str,
    value: Any,
    spec: FieldSpec,
    rel_path: str,
) -> list[str]:
    expected_type, _required, min_val, non_empty, _ref_cat = spec
    errs: list[str] = []
    prefix = f"{rel_path} [{category}:{proto_id}.{field_name}]"

    if expected_type == "int":
        if isinstance(value, bool) or not isinstance(value, int):
            errs.append(f"{prefix}: expected integer")
        elif min_val is not None and value < min_val:
            errs.append(f"{prefix}: value {value} < minimum {min_val}")
    elif expected_type == "number":
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            errs.append(f"{prefix}: expected number")
        elif min_val is not None and float(value) < min_val:
            errs.append(f"{prefix}: value {value} < minimum {min_val}")
    elif expected_type == "bool":
        if not isinstance(value, bool):
            errs.append(f"{prefix}: expected boolean")
    elif expected_type == "str":
        if not isinstance(value, str):
            errs.append(f"{prefix}: expected string")
        elif non_empty and not value:
            errs.append(f"{prefix}: must not be empty")
    elif expected_type == "str_list":
        if not isinstance(value, list) or any(
            not isinstance(x, str) or not x for x in value
        ):
            errs.append(f"{prefix}: expected list of non-empty strings")
        elif non_empty and len(value) == 0:
            errs.append(f"{prefix}: must contain at least one entry")
    return errs


def validate_data_toml(
    text: str,
    rel_path: str,
    seen_prototypes: dict[str, dict[str, dict[str, Any]]],
    errors: list[str],
) -> dict[str, Any]:
    try:
        root = tomllib.loads(text)
    except tomllib.TOMLDecodeError as exc:
        errors.append(f"{rel_path}: TOML parse error: {exc}")
        return {}

    counts: dict[str, int] = {}
    override_count = 0

    for top_key, node in root.items():
        if top_key == "override":
            if isinstance(node, list):
                for entry in node:
                    if not isinstance(entry, dict):
                        errors.append(
                            f"{rel_path}: [[override]] entries must be tables"
                        )
                        continue
                    cat = entry.get("category", entry.get("type"))
                    pid = entry.get("id")
                    if (
                        not isinstance(cat, str)
                        or not cat
                        or not isinstance(pid, str)
                        or not pid
                    ):
                        errors.append(
                            f"{rel_path}: [[override]] requires non-empty 'category' and 'id'"
                        )
                        continue
                    schema = BUILTIN_SCHEMAS.get(cat, {})
                    for fk, fv in entry.items():
                        if fk in ("category", "type", "id"):
                            continue
                        if fk in schema:
                            errors.extend(
                                validate_field_value(
                                    cat, pid, fk, fv, schema[fk], rel_path
                                )
                            )
                    override_count += 1
            elif isinstance(node, dict):
                for cat, cat_tbl in node.items():
                    if not isinstance(cat_tbl, dict):
                        errors.append(f"{rel_path}: [override.{cat}] must be a table")
                        continue
                    schema = BUILTIN_SCHEMAS.get(cat, {})
                    for pid, patch_tbl in cat_tbl.items():
                        if not isinstance(patch_tbl, dict):
                            errors.append(
                                f"{rel_path}: [override.{cat}.{pid}] must be a table"
                            )
                            continue
                        for fk, fv in patch_tbl.items():
                            if fk in schema:
                                errors.extend(
                                    validate_field_value(
                                        cat, pid, fk, fv, schema[fk], rel_path
                                    )
                                )
                        override_count += 1
            else:
                errors.append(
                    f"{rel_path}: 'override' must be table or array of tables"
                )
            continue

        if not isinstance(node, list):
            errors.append(
                f"{rel_path}: top-level section '{top_key}' must be an array of tables ([[{top_key}]])"
            )
            continue

        schema = BUILTIN_SCHEMAS.get(top_key, {})
        cat_bucket = seen_prototypes.setdefault(top_key, {})

        for idx, entry in enumerate(node):
            if not isinstance(entry, dict):
                errors.append(f"{rel_path}: [[{top_key}]][{idx}] must be a table")
                continue
            pid = entry.get("id")
            if not isinstance(pid, str) or not is_valid_identifier(pid):
                errors.append(
                    f"{rel_path}: [[{top_key}]][{idx}] missing or invalid 'id'"
                )
                continue
            if pid in cat_bucket:
                errors.append(
                    f"{rel_path}: duplicate prototype '{top_key}:{pid}' within pack"
                )
                continue

            for fname, spec in schema.items():
                if fname not in entry:
                    if spec[1]:  # required
                        errors.append(
                            f"{rel_path} [{top_key}:{pid}]: missing required field '{fname}'"
                        )
                else:
                    errors.extend(
                        validate_field_value(
                            top_key, pid, fname, entry[fname], spec, rel_path
                        )
                    )

            cat_bucket[pid] = entry
            counts[top_key] = counts.get(top_key, 0) + 1

    meta: dict[str, Any] = {"prototypes": counts}
    if override_count:
        meta["overrides"] = override_count
    return meta


def validate_png(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 33 or not raw.startswith(PNG_SIGNATURE):
        raise CookError(f"{rel_path}: invalid PNG signature")

    pos = 8
    seen_ihdr = False
    seen_idat = False
    seen_iend = False
    meta: dict[str, Any] = {}

    while pos < len(raw):
        if pos + 12 > len(raw):
            raise CookError(f"{rel_path}: truncated PNG chunk header at offset {pos}")
        length = struct.unpack(">I", raw[pos : pos + 4])[0]
        chunk_type = raw[pos + 4 : pos + 8]
        data_start = pos + 8
        data_end = data_start + length
        crc_end = data_end + 4
        if crc_end > len(raw):
            raise CookError(
                f"{rel_path}: truncated PNG chunk {chunk_type!r} (length {length})"
            )

        chunk_data = raw[data_start:data_end]
        expected_crc = struct.unpack(">I", raw[data_end:crc_end])[0]
        actual_crc = zlib.crc32(chunk_type + chunk_data) & 0xFFFFFFFF
        if actual_crc != expected_crc:
            raise CookError(
                f"{rel_path}: PNG CRC32 mismatch in {chunk_type.decode('latin1')} chunk"
            )

        if not seen_ihdr:
            if chunk_type != b"IHDR" or length != 13:
                raise CookError(f"{rel_path}: PNG must begin with 13-byte IHDR chunk")
            width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(
                ">IIBBBBB", chunk_data
            )
            if width == 0 or height == 0:
                raise CookError(f"{rel_path}: PNG dimensions must be non-zero")
            if (
                color_type not in PNG_VALID_DEPTHS
                or bit_depth not in PNG_VALID_DEPTHS[color_type]
            ):
                raise CookError(
                    f"{rel_path}: invalid PNG color_type={color_type} bit_depth={bit_depth}"
                )
            if comp != 0 or filt != 0 or interlace not in (0, 1):
                raise CookError(f"{rel_path}: unsupported PNG IHDR flags")
            seen_ihdr = True
            meta = {
                "bit_depth": bit_depth,
                "color_type": color_type,
                "height": height,
                "width": width,
            }
        elif chunk_type == b"IDAT":
            seen_idat = True
        elif chunk_type == b"IEND":
            if length != 0:
                raise CookError(f"{rel_path}: PNG IEND chunk must have zero length")
            seen_iend = True
            pos = crc_end
            break

        pos = crc_end

    if not seen_ihdr or not seen_idat or not seen_iend:
        raise CookError(f"{rel_path}: PNG missing required IHDR/IDAT/IEND chunks")
    if pos != len(raw):
        raise CookError(f"{rel_path}: trailing bytes after PNG IEND chunk")
    return meta


def validate_ktx2(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 80 or not raw.startswith(KTX2_SIGNATURE):
        raise CookError(f"{rel_path}: invalid KTX2 signature or truncated header")
    (
        vk_format,
        type_size,
        pixel_width,
        pixel_height,
        _pixel_depth,
        _layer_count,
        face_count,
        level_count,
        supercompression_scheme,
    ) = struct.unpack("<IIIIIIIII", raw[12:48])
    if pixel_width == 0 or pixel_height == 0:
        raise CookError(f"{rel_path}: KTX2 dimensions must be non-zero")
    if face_count not in (0, 1, 6):
        raise CookError(f"{rel_path}: invalid KTX2 face_count={face_count}")
    if supercompression_scheme not in (0, 1, 2, 3):
        raise CookError(
            f"{rel_path}: unsupported KTX2 supercompression_scheme={supercompression_scheme}"
        )
    levels = max(1, level_count)
    level_index_end = 80 + levels * 24
    if len(raw) < level_index_end:
        raise CookError(f"{rel_path}: truncated KTX2 level index table")
    for idx in range(levels):
        off = 80 + idx * 24
        byte_offset, byte_length, _uncomp_len = struct.unpack(
            "<QQQ", raw[off : off + 24]
        )
        if byte_offset + byte_length > len(raw):
            raise CookError(
                f"{rel_path}: KTX2 level {idx} range [{byte_offset}, {byte_offset + byte_length}) exceeds file size"
            )
    return {
        "height": pixel_height,
        "level_count": levels,
        "supercompression_scheme": supercompression_scheme,
        "type_size": type_size,
        "vk_format": vk_format,
        "width": pixel_width,
    }


def validate_wav(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 44 or raw[0:4] != b"RIFF" or raw[8:12] != b"WAVE":
        raise CookError(f"{rel_path}: invalid RIFF/WAVE header")

    pos = 12
    fmt_meta: dict[str, Any] | None = None
    data_bytes = 0
    seen_data = False

    while pos + 8 <= len(raw):
        chunk_id = raw[pos : pos + 4]
        chunk_size = struct.unpack("<I", raw[pos + 4 : pos + 8])[0]
        data_start = pos + 8
        data_end = data_start + chunk_size
        if data_end > len(raw):
            raise CookError(f"{rel_path}: truncated WAV chunk {chunk_id!r}")

        if chunk_id == b"fmt ":
            if chunk_size < 16:
                raise CookError(f"{rel_path}: WAV fmt chunk too small ({chunk_size})")
            audio_fmt, channels, sample_rate, _byte_rate, _block_align, bits = (
                struct.unpack("<HHIIHH", raw[data_start : data_start + 16])
            )
            if audio_fmt not in (1, 3):
                raise CookError(
                    f"{rel_path}: unsupported WAV format tag {audio_fmt} (expected PCM=1 or IEEE float=3)"
                )
            if channels < 1 or channels > 8:
                raise CookError(f"{rel_path}: invalid WAV channel count {channels}")
            if sample_rate < 8000 or sample_rate > 192000:
                raise CookError(f"{rel_path}: invalid WAV sample rate {sample_rate}")
            if bits not in (8, 16, 24, 32):
                raise CookError(f"{rel_path}: unsupported WAV bit depth {bits}")
            fmt_meta = {
                "audio_format": "pcm" if audio_fmt == 1 else "float",
                "bits_per_sample": bits,
                "channels": channels,
                "sample_rate": sample_rate,
            }
        elif chunk_id == b"data":
            seen_data = True
            data_bytes = chunk_size

        # RIFF chunks are word-aligned (pad byte when odd size).
        pos = data_end + (chunk_size & 1)

    if fmt_meta is None:
        raise CookError(f"{rel_path}: WAV missing fmt chunk")
    if not seen_data or data_bytes == 0:
        raise CookError(f"{rel_path}: WAV missing non-empty data chunk")

    fmt_meta["data_bytes"] = data_bytes
    return fmt_meta


def validate_ogg(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 28 or raw[0:4] != b"OggS":
        raise CookError(f"{rel_path}: invalid OggS capture pattern")

    pos = 0
    pages = 0
    codec = "unknown"

    while pos < len(raw):
        if pos + 27 > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg page header at offset {pos}")
        if raw[pos : pos + 4] != b"OggS":
            raise CookError(f"{rel_path}: expected OggS page marker at offset {pos}")
        version = raw[pos + 4]
        if version != 0:
            raise CookError(f"{rel_path}: unsupported Ogg stream version {version}")
        num_segments = raw[pos + 26]
        seg_table_end = pos + 27 + num_segments
        if seg_table_end > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg segment table")
        body_len = sum(raw[pos + 27 : seg_table_end])
        page_end = seg_table_end + body_len
        if page_end > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg page payload")

        if pages == 0:
            payload = raw[seg_table_end:page_end]
            if payload.startswith(b"\x01vorbis"):
                codec = "vorbis"
            elif payload.startswith(b"OpusHead"):
                codec = "opus"

        pages += 1
        pos = page_end

    if pages == 0:
        raise CookError(f"{rel_path}: empty Ogg stream")
    return {"codec": codec, "pages": pages}


def validate_luau(text: str, rel_path: str) -> dict[str, Any]:
    if UNSAFE_REQUIRE_RE.search(text):
        raise CookError(f"{rel_path}: disallowed path traversal in require()")
    return {"lines": text.count("\n") + (0 if not text or text.endswith("\n") else 1)}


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


def _write_deterministic_entry(
    zf: zipfile.ZipFile,
    arcname: str,
    payload: bytes,
    compression: str,
    compress_level: int,
) -> None:
    info = zipfile.ZipInfo(filename=arcname, date_time=DETERMINISTIC_ZIP_DATE)
    info.create_system = 3  # UNIX
    info.external_attr = DETERMINISTIC_EXTERNAL_ATTR
    if compression == "store":
        info.compress_type = zipfile.ZIP_STORED
        zf.writestr(info, payload)
    else:
        info.compress_type = zipfile.ZIP_DEFLATED
        zf.writestr(
            info,
            payload,
            compress_type=zipfile.ZIP_DEFLATED,
            compresslevel=compress_level,
        )


def cook_pack(
    source_dir: Path,
    output_pk4: Path | None = None,
    *,
    validate_only: bool = False,
    compression_level: int = 6,
    strict_refs: bool = False,
    emit_manifest: Path | None = None,
) -> dict[str, Any]:
    res = validate_source_dir(source_dir, strict_refs=strict_refs)
    if not res.ok:
        joined = "\n  - ".join(res.errors)
        raise CookError(
            f"validation failed with {len(res.errors)} error(s):\n  - {joined}"
        )

    entry_dicts = [
        e.to_manifest_dict() for e in sorted(res.entries, key=lambda x: x.path)
    ]
    pack_digest = compute_pack_digest(entry_dicts)

    manifest: dict[str, Any] = {
        "cooker": "openbof_cook",
        "entries": entry_dicts,
        "format_version": COOK_FORMAT_VERSION,
        "pack": res.pack_meta,
        "pack_sha256": pack_digest,
        "prototype_counts": res.prototype_counts,
    }
    manifest_bytes = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode(
        "utf-8"
    )

    if emit_manifest is not None:
        emit_manifest.parent.mkdir(parents=True, exist_ok=True)
        emit_manifest.write_bytes(manifest_bytes)

    if validate_only:
        return manifest

    if output_pk4 is None:
        raise CookError("output .pk4 path is required unless --validate-only is set")

    output_pk4.parent.mkdir(parents=True, exist_ok=True)

    # Combine content entries + cook_manifest.json in strict lexicographical order.
    all_items: list[tuple[str, bytes, str]] = [
        (e.path, e.payload, e.compression) for e in res.entries
    ]
    all_items.append(("cook_manifest.json", manifest_bytes, "deflate"))
    all_items.sort(key=lambda item: item[0])

    # Running worlds keep the previous file open. Publish a complete new file
    # on the same filesystem so they can finish reading their original bytes.
    with tempfile.TemporaryDirectory(dir=output_pk4.parent) as staging:
        candidate = Path(staging) / output_pk4.name
        with candidate.open("wb") as stream:
            with zipfile.ZipFile(stream, mode="w") as zf:
                for arcname, payload, comp in all_items:
                    _write_deterministic_entry(
                        zf, arcname, payload, comp, compression_level
                    )
            stream.flush()
            os.fsync(stream.fileno())
        candidate.replace(output_pk4)

    return manifest


def verify_pack(pk4_path: Path) -> dict[str, Any]:
    if not pk4_path.is_file():
        raise CookError(f".pk4 archive not found: {pk4_path}")

    try:
        zf = zipfile.ZipFile(pk4_path, mode="r")
    except zipfile.BadZipFile as exc:
        raise CookError(f"{pk4_path}: corrupt zip archive: {exc}") from exc

    with zf:
        bad = zf.testzip()
        if bad is not None:
            raise CookError(f"{pk4_path}: CRC mismatch in entry '{bad}'")

        infos = zf.infolist()
        names = [info.filename for info in infos]
        if len(names) != len(set(names)):
            raise CookError(f"{pk4_path}: duplicate archive entries detected")

        for info in infos:
            if info.flag_bits & 0x1:
                raise CookError(
                    f"{pk4_path}: encrypted entry '{info.filename}' disallowed"
                )
            if info.filename.startswith("/") or ".." in info.filename.split("/"):
                raise CookError(f"{pk4_path}: unsafe archive path '{info.filename}'")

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

        expected_by_path: dict[str, dict[str, Any]] = {}
        for entry in manifest_entries:
            path = entry.get("path")
            if not isinstance(path, str) or path in expected_by_path:
                raise CookError(
                    f"{pk4_path}: invalid or duplicate manifest entry '{path}'"
                )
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


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="openbof_cook",
        description="OpenBOF3 deterministic mod asset validator & .pk4 pack cooker.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_cook = sub.add_parser(
        "cook", help="Validate and cook a source mod directory into a .pk4 pack."
    )
    p_cook.add_argument(
        "source",
        type=Path,
        help="Source mod directory containing pack.toml or mod.toml.",
    )
    p_cook.add_argument("-o", "--output", type=Path, help="Output .pk4 archive path.")
    p_cook.add_argument(
        "--validate-only",
        action="store_true",
        help="Validate source folder without writing .pk4.",
    )
    p_cook.add_argument(
        "--compression-level",
        type=int,
        default=6,
        help="Deflate level (0-9, default 6).",
    )
    p_cook.add_argument(
        "--strict-refs",
        action="store_true",
        help="Require all prototype cross-references to resolve inside this pack.",
    )
    p_cook.add_argument(
        "--emit-manifest",
        type=Path,
        help="Optional sidecar path to write cook_manifest.json.",
    )
    p_cook.add_argument(
        "--json", action="store_true", help="Print manifest summary as JSON."
    )

    p_verify = sub.add_parser(
        "verify", help="Verify .pk4 archive integrity and SHA-256 checksums."
    )
    p_verify.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_verify.add_argument(
        "--json", action="store_true", help="Print verified manifest as JSON."
    )

    p_inspect = sub.add_parser("inspect", help="Inspect a cooked .pk4 pack summary.")
    p_inspect.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_inspect.add_argument(
        "--json", action="store_true", help="Print inspection output as JSON."
    )

    p_extract = sub.add_parser(
        "extract", help="Safely extract a cooked .pk4 pack to a directory."
    )
    p_extract.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_extract.add_argument(
        "-o", "--output", type=Path, required=True, help="Destination directory."
    )
    p_extract.add_argument(
        "--no-verify",
        action="store_true",
        help="Skip SHA-256 verification before extracting.",
    )

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    try:
        if args.command == "cook":
            manifest = cook_pack(
                args.source,
                args.output,
                validate_only=args.validate_only,
                compression_level=args.compression_level,
                strict_refs=args.strict_refs,
                emit_manifest=args.emit_manifest,
            )
            if args.json:
                print(json.dumps(manifest, indent=2, sort_keys=True))
            else:
                mode = "Validated" if args.validate_only else f"Cooked -> {args.output}"
                print(
                    f"{mode} [{manifest['pack']['id']} v{manifest['pack']['version']}] "
                    f"entries={len(manifest['entries'])} sha256={manifest['pack_sha256'][:16]}..."
                )
            return 0

        if args.command == "verify":
            manifest = verify_pack(args.pack)
            if args.json:
                print(json.dumps(manifest, indent=2, sort_keys=True))
            else:
                print(
                    f"OK [{manifest['pack']['id']} v{manifest['pack']['version']}] "
                    f"entries={len(manifest['entries'])} pack_sha256={manifest['pack_sha256']}"
                )
            return 0

        if args.command == "inspect":
            summary = inspect_pack(args.pack)
            if args.json:
                print(json.dumps(summary, indent=2, sort_keys=True))
            else:
                p = summary["pack"]
                print(f"Pack:        {p['id']} v{p['version']} ({p['type']})")
                print(f"Entries:     {summary['entry_count']}")
                print(
                    f"Size:        {summary['compressed_bytes']} / {summary['uncompressed_bytes']} bytes"
                )
                print(f"SHA-256:     {summary['pack_sha256']}")
                if summary["prototype_counts"]:
                    print(f"Prototypes:  {summary['prototype_counts']}")
            return 0

        if args.command == "extract":
            extract_pack(args.pack, args.output, verify=not args.no_verify)
            print(f"Extracted {args.pack} -> {args.output}")
            return 0
    except CookError as exc:
        print(f"openbof_cook: error: {exc}", file=sys.stderr)
        return 1

    return 1


if __name__ == "__main__":
    raise SystemExit(main())
