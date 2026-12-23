"""Manifest and built-in prototype data validation for the OpenBOF3 cooker."""

from __future__ import annotations

import tomllib
from typing import Any

from .model import (
    BUILTIN_SCHEMAS,
    SEMVER_RE,
    VALID_PACK_KINDS,
    CookError,
    FieldSpec,
    is_valid_identifier,
)


def _require_str_array(section: dict[str, Any], key: str, rel_path: str) -> list[str]:
    val = section.get(key, [])
    if not isinstance(val, list) or any(not isinstance(x, str) or not x for x in val):
        raise CookError(f"{rel_path}: '{key}' must be an array of non-empty strings")
    return list(val)


def _parse_dependencies(deps_raw: Any, rel_path: str) -> dict[str, str]:
    dependencies: dict[str, str] = {}
    if isinstance(deps_raw, dict):
        for dep_id, dep_ver in sorted(deps_raw.items()):
            if not isinstance(dep_ver, str) or not SEMVER_RE.match(dep_ver):
                raise CookError(
                    f"{rel_path}: dependency '{dep_id}' version must be valid semver"
                )
            dependencies[dep_id] = dep_ver
        return dependencies
    if isinstance(deps_raw, list):
        for entry in deps_raw:
            if not isinstance(entry, dict) or not isinstance(entry.get("id"), str):
                raise CookError(
                    f"{rel_path}: dependency array entries must be tables with 'id'"
                )
            dep_ver = entry.get("min_version", entry.get("version", "0.0.0"))
            if not isinstance(dep_ver, str) or not SEMVER_RE.match(dep_ver):
                raise CookError(f"{rel_path}: invalid dependency version '{dep_ver}'")
            dependencies[entry["id"]] = dep_ver
        return dependencies
    raise CookError(f"{rel_path}: 'dependencies' must be a table or array of tables")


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

    load_after = _require_str_array(section, "load_after", rel_path)
    conflicts = _require_str_array(section, "conflicts", rel_path)
    replaces = _require_str_array(section, "replaces", rel_path)
    dependencies = _parse_dependencies(
        section.get("dependencies", root.get("dependencies", {})), rel_path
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


def _check_numeric(
    prefix: str, value: Any, min_val: Any, *, allow_float: bool
) -> list[str]:
    valid_types = (int, float) if allow_float else int
    label = "number" if allow_float else "integer"
    if isinstance(value, bool) or not isinstance(value, valid_types):
        return [f"{prefix}: expected {label}"]
    numeric = float(value) if allow_float else value
    if min_val is not None and numeric < min_val:
        return [f"{prefix}: value {value} < minimum {min_val}"]
    return []


def _check_str(prefix: str, value: Any, non_empty: bool) -> list[str]:
    if not isinstance(value, str):
        return [f"{prefix}: expected string"]
    if non_empty and not value:
        return [f"{prefix}: must not be empty"]
    return []


def _check_str_list(prefix: str, value: Any, non_empty: bool) -> list[str]:
    if not isinstance(value, list) or any(
        not isinstance(x, str) or not x for x in value
    ):
        return [f"{prefix}: expected list of non-empty strings"]
    if non_empty and len(value) == 0:
        return [f"{prefix}: must contain at least one entry"]
    return []


def validate_field_value(
    category: str,
    proto_id: str,
    field_name: str,
    value: Any,
    spec: FieldSpec,
    rel_path: str,
) -> list[str]:
    expected_type, _required, min_val, non_empty, _ref_cat = spec
    prefix = f"{rel_path} [{category}:{proto_id}.{field_name}]"
    if expected_type == "int":
        return _check_numeric(prefix, value, min_val, allow_float=False)
    if expected_type == "number":
        return _check_numeric(prefix, value, min_val, allow_float=True)
    if expected_type == "bool":
        return [] if isinstance(value, bool) else [f"{prefix}: expected boolean"]
    if expected_type == "str":
        return _check_str(prefix, value, non_empty)
    if expected_type == "str_list":
        return _check_str_list(prefix, value, non_empty)
    return []


def _validate_override_fields(
    cat: str,
    pid: str,
    entry: dict[str, Any],
    rel_path: str,
    errors: list[str],
    *,
    skip_keys: tuple[str, ...] = (),
) -> None:
    schema = BUILTIN_SCHEMAS.get(cat, {})
    for fk, fv in entry.items():
        if fk in skip_keys or fk not in schema:
            continue
        errors.extend(validate_field_value(cat, pid, fk, fv, schema[fk], rel_path))


def _validate_override_list(
    entries: list[Any], rel_path: str, errors: list[str]
) -> int:
    count = 0
    for entry in entries:
        if not isinstance(entry, dict):
            errors.append(f"{rel_path}: [[override]] entries must be tables")
            continue
        cat = entry.get("category", entry.get("type"))
        pid = entry.get("id")
        if not isinstance(cat, str) or not cat or not isinstance(pid, str) or not pid:
            errors.append(
                f"{rel_path}: [[override]] requires non-empty 'category' and 'id'"
            )
            continue
        _validate_override_fields(
            cat, pid, entry, rel_path, errors, skip_keys=("category", "type", "id")
        )
        count += 1
    return count


def _validate_override_table(
    node: dict[str, Any], rel_path: str, errors: list[str]
) -> int:
    count = 0
    for cat, cat_tbl in node.items():
        if not isinstance(cat_tbl, dict):
            errors.append(f"{rel_path}: [override.{cat}] must be a table")
            continue
        for pid, patch_tbl in cat_tbl.items():
            if not isinstance(patch_tbl, dict):
                errors.append(f"{rel_path}: [override.{cat}.{pid}] must be a table")
                continue
            _validate_override_fields(cat, pid, patch_tbl, rel_path, errors)
            count += 1
    return count


def _validate_override_section(node: Any, rel_path: str, errors: list[str]) -> int:
    if isinstance(node, list):
        return _validate_override_list(node, rel_path, errors)
    if isinstance(node, dict):
        return _validate_override_table(node, rel_path, errors)
    errors.append(f"{rel_path}: 'override' must be table or array of tables")
    return 0


def _validate_prototype_entry(
    top_key: str,
    idx: int,
    entry: Any,
    schema: dict[str, FieldSpec],
    cat_bucket: dict[str, dict[str, Any]],
    rel_path: str,
    errors: list[str],
) -> bool:
    if not isinstance(entry, dict):
        errors.append(f"{rel_path}: [[{top_key}]][{idx}] must be a table")
        return False
    pid = entry.get("id")
    if not isinstance(pid, str) or not is_valid_identifier(pid):
        errors.append(f"{rel_path}: [[{top_key}]][{idx}] missing or invalid 'id'")
        return False
    if pid in cat_bucket:
        errors.append(f"{rel_path}: duplicate prototype '{top_key}:{pid}' within pack")
        return False
    for fname, spec in schema.items():
        if fname not in entry:
            if spec[1]:  # required
                errors.append(
                    f"{rel_path} [{top_key}:{pid}]: missing required field '{fname}'"
                )
        else:
            errors.extend(
                validate_field_value(top_key, pid, fname, entry[fname], spec, rel_path)
            )
    cat_bucket[pid] = entry
    return True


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
            override_count += _validate_override_section(node, rel_path, errors)
            continue
        if not isinstance(node, list):
            errors.append(
                f"{rel_path}: top-level section '{top_key}' must be an array of tables ([[{top_key}]])"
            )
            continue
        schema = BUILTIN_SCHEMAS.get(top_key, {})
        cat_bucket = seen_prototypes.setdefault(top_key, {})
        for idx, entry in enumerate(node):
            if _validate_prototype_entry(
                top_key, idx, entry, schema, cat_bucket, rel_path, errors
            ):
                counts[top_key] = counts.get(top_key, 0) + 1

    meta: dict[str, Any] = {"prototypes": counts}
    if override_count:
        meta["overrides"] = override_count
    return meta
