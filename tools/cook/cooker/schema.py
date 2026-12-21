"""Manifest and built-in prototype data validation for the OpenBOF3 cooker."""

from __future__ import annotations

from typing import Any

import tomllib

from .model import (
    BUILTIN_SCHEMAS,
    SEMVER_RE,
    VALID_PACK_KINDS,
    CookError,
    FieldSpec,
    is_valid_identifier,
)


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
