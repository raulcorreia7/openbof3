"""Cohesive package modules behind the ``openbof_cook`` CLI."""

from __future__ import annotations

from .cli import build_arg_parser, main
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
    COOK_FORMAT_VERSION,
    DETERMINISTIC_EXTERNAL_ATTR,
    DETERMINISTIC_ZIP_DATE,
    IDENTIFIER_RE,
    IGNORED_NAMES,
    KTX2_SIGNATURE,
    PNG_SIGNATURE,
    PNG_VALID_DEPTHS,
    SEMVER_RE,
    TEXT_NORMALIZE_EXTS,
    UNSAFE_REQUIRE_RE,
    VALID_PACK_KINDS,
    CookedEntry,
    CookError,
    FieldSpec,
    ValidationResult,
    compute_pack_digest,
    is_valid_identifier,
    sha256_hex,
)
from .readers import extract_pack, inspect_pack, verify_pack
from .schema import (
    parse_and_validate_manifest,
    validate_data_toml,
    validate_field_value,
)
from .validation import classify_entry, validate_source_dir
from .writers import _write_deterministic_entry, cook_pack

__all__ = [
    "ALREADY_COMPRESSED_EXTS",
    "BUILTIN_SCHEMAS",
    "COOK_FORMAT_VERSION",
    "DETERMINISTIC_EXTERNAL_ATTR",
    "DETERMINISTIC_ZIP_DATE",
    "IDENTIFIER_RE",
    "IGNORED_NAMES",
    "KTX2_SIGNATURE",
    "PNG_SIGNATURE",
    "PNG_VALID_DEPTHS",
    "SEMVER_RE",
    "TEXT_NORMALIZE_EXTS",
    "UNSAFE_REQUIRE_RE",
    "VALID_PACK_KINDS",
    "CookError",
    "CookedEntry",
    "FieldSpec",
    "ValidationResult",
    "_write_deterministic_entry",
    "build_arg_parser",
    "classify_entry",
    "compute_pack_digest",
    "cook_pack",
    "extract_pack",
    "inspect_pack",
    "is_valid_identifier",
    "main",
    "normalize_text_bytes",
    "parse_and_validate_manifest",
    "sha256_hex",
    "validate_data_toml",
    "validate_field_value",
    "validate_ktx2",
    "validate_luau",
    "validate_ogg",
    "validate_png",
    "validate_source_dir",
    "validate_wav",
    "verify_pack",
]
