"""Core data types, constants and prototype schemas for the OpenBOF3 cooker."""

from __future__ import annotations

import hashlib
import re
from dataclasses import dataclass, field
from typing import Any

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
