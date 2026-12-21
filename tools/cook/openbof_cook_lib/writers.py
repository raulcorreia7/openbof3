"""Deterministic .pk4 archive writer and manifest emission."""

from __future__ import annotations

import json
import os
import tempfile
import zipfile
from pathlib import Path
from typing import Any

from .model import (
    COOK_FORMAT_VERSION,
    DETERMINISTIC_EXTERNAL_ATTR,
    DETERMINISTIC_ZIP_DATE,
    CookError,
    compute_pack_digest,
)
from .validation import validate_source_dir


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
