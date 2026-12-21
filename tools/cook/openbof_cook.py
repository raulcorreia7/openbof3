#!/usr/bin/env python3
"""OpenBOF3 fast, deterministic mod asset validator & .pk4 pack cooker.

Validates plain source mod directories (TOML + PNG + WAV/OGG + Luau) and cooks them into
byte-for-byte deterministic runtime .pk4 ZIP packs with embedded cook_manifest.json and
per-file + aggregate SHA-256 checksums.
"""

from __future__ import annotations

import os

from openbof_cook_lib import (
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
    _write_deterministic_entry,
    build_arg_parser,
    classify_entry,
    compute_pack_digest,
    cook_pack,
    extract_pack,
    inspect_pack,
    is_valid_identifier,
    main,
    normalize_text_bytes,
    parse_and_validate_manifest,
    sha256_hex,
    validate_data_toml,
    validate_field_value,
    validate_ktx2,
    validate_luau,
    validate_ogg,
    validate_png,
    validate_source_dir,
    validate_wav,
    verify_pack,
)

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
    "os",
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


if __name__ == "__main__":
    raise SystemExit(main())
