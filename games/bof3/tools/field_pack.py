#!/usr/bin/env python3
"""Convert a source-verified field pack EMI export (ZIP or directory) into an OpenBOF pack directory."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import tempfile
import tomllib
import unicodedata
import zipfile
from contextlib import nullcontext
from pathlib import Path, PurePosixPath
from typing import BinaryIO

# SessionDisc and the SDK impose these same limits on archives and documents.
ARCHIVE_BUDGET = 256 * 1024 * 1024
DOCUMENT_LIMIT = 16 * 1024 * 1024
SECTOR = 0x800
HEADER = struct.Struct("<II8s")
ENTRY = struct.Struct("<II4sHH")
MAX_SLOTS = (SECTOR - HEADER.size) // ENTRY.size
ARCHIVE_RE = re.compile(r"BIN/[A-Z0-9_]+/[A-Z0-9_]+\.EMI")
DIGEST_RE = re.compile(r"[0-9a-f]{64}")
ID_RE = re.compile(r"[A-Za-z0-9_.:/-]{1,128}")
MANIFEST = "assets/entries.toml"
CATALOG = "assets/catalog.json"
ENTRY_KEYS = {"archive", "entry", "sha256", "file"}
CATALOG_KEYS = {"version", "disc", "entries"}
RECORD_KEYS = {
    "archive",
    "entry",
    "type",
    "address",
    "size",
    "sha256",
    "replacement_size",
    "replacement_sha256",
    "file",
}


def safe_path(value: object) -> str:
    if not isinstance(value, str) or not value or "\\" in value or ":" in value:
        raise ValueError(f"invalid relative path {value!r}")
    path = PurePosixPath(value)
    if (
        path.is_absolute()
        or not path.parts
        or path.as_posix() != value
        or ".." in path.parts
    ):
        raise ValueError(f"invalid canonical relative path {value!r}")
    if any(
        ord(c) < 0x20
        or unicodedata.category(c) in {"Cc", "Zl", "Zp"}
        or 0xD800 <= ord(c) <= 0xDFFF
        for c in value
    ):
        raise ValueError(f"invalid characters in path {value!r}")
    return value


def integer(value: object, where: str, low: int, high: int) -> int:
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{where}: expected integer in {low}..{high}")
    return value


def read_utf8(data: bytes, where: str) -> str:
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ValueError(f"{where}: invalid UTF-8") from exc


class Export:
    """Read one field pack export directory or ZIP without extracting it."""

    def __init__(self, source: Path, archive: zipfile.ZipFile | None):
        self._zip = archive
        self._root = source.resolve()
        self._members = {}
        if archive is None:
            return
        for info in archive.infolist():
            raw = info.orig_filename
            name = safe_path(raw[:-1] if info.is_dir() else raw)
            if name in self._members:
                raise ValueError(f"{source}: duplicate ZIP member {name}")
            if info.flag_bits & 1:
                raise ValueError(f"{source}: encrypted ZIP member {name}")
            self._members[name] = info

    def has(self, name: str) -> bool:
        if self._zip is not None:
            return name in self._members
        target = self._root / name
        return target.exists() or target.is_symlink()

    def open(self, name: str) -> BinaryIO:
        if self._zip is not None:
            info = self._members.get(name)
            if info is None or info.is_dir():
                raise ValueError(f"{name}: missing from export")
            return self._zip.open(info)
        target = (self._root / safe_path(name)).resolve()
        if not target.is_relative_to(self._root) or not target.is_file():
            raise ValueError(f"{name}: missing from export or escapes source")
        return target.open("rb")

    def read(self, name: str) -> bytes:
        with self.open(name) as stream:
            data = stream.read(DOCUMENT_LIMIT + 1)
        if len(data) > DOCUMENT_LIMIT:
            raise ValueError(f"{name}: document exceeds size limit")
        return data


def _parse_manifest_row(
    index: int, row: object, seen_targets: set, seen_files: set
) -> dict:
    where = f"{MANIFEST} row {index}"
    if not isinstance(row, dict) or set(row) != ENTRY_KEYS:
        raise ValueError(f"{where}: expected fields {sorted(ENTRY_KEYS)}")
    archive = row["archive"]
    if not isinstance(archive, str) or not ARCHIVE_RE.fullmatch(archive):
        raise ValueError(f"{where}: invalid canonical archive {archive!r}")
    entry = integer(row["entry"], f"{where} entry", 0, MAX_SLOTS - 1)
    sha256 = row["sha256"]
    if not isinstance(sha256, str) or not DIGEST_RE.fullmatch(sha256):
        raise ValueError(f"{where}: invalid original sha256")
    file = safe_path(row["file"])
    if not file.startswith("assets/") or file in {MANIFEST, CATALOG}:
        raise ValueError(f"{where}: file must be a canonical assets/ path")
    target = (archive, entry)
    if target in seen_targets or file in seen_files:
        raise ValueError(f"{where}: duplicate path or EMI target")
    seen_targets.add(target)
    seen_files.add(file)
    return {"archive": archive, "entry": entry, "sha256": sha256, "file": file}


def parse_manifest(export: Export) -> list[dict]:
    if not export.has(MANIFEST):
        raise ValueError(f"missing {MANIFEST}")
    text = read_utf8(export.read(MANIFEST), MANIFEST)
    try:
        document = tomllib.loads(text)
    except tomllib.TOMLDecodeError as exc:
        raise ValueError(f"{MANIFEST}: {exc}") from exc
    if (
        set(document) != {"entries"}
        or not isinstance(document["entries"], list)
        or not document["entries"]
    ):
        raise ValueError(f"{MANIFEST}: expected nonempty [[entries]]")

    seen_targets: set = set()
    seen_files: set = set()
    return [
        _parse_manifest_row(index, row, seen_targets, seen_files)
        for index, row in enumerate(document["entries"])
    ]


def catalog_object(pairs: list[tuple[str, object]]) -> dict:
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError(f"{CATALOG}: duplicate JSON field")
    return obj


def _validate_catalog_record(index: int, record: object, row: dict) -> None:
    where = f"{CATALOG} row {index}"
    if not isinstance(record, dict) or set(record) != RECORD_KEYS:
        raise ValueError(f"{where}: expected fields {sorted(RECORD_KEYS)}")
    if (
        record["archive"] != row["archive"].lower()
        or record["file"] != row["file"]
        or record["sha256"] != row["sha256"]
    ):
        raise ValueError(f"{where}: does not match {MANIFEST} row")
    if integer(record["entry"], f"{where} entry", 0, MAX_SLOTS - 1) != row["entry"]:
        raise ValueError(f"{where}: does not match {MANIFEST} row")
    integer(record["type"], f"{where} type", 0, 0xFFFF)
    integer(record["address"], f"{where} address", 0, 0xFFFFFFFF)
    size = integer(record["size"], f"{where} size", 0, 0xFFFFFFFF)
    replacement_size = integer(
        record["replacement_size"], f"{where} replacement_size", 0, 0xFFFFFFFF
    )
    if size != replacement_size:
        raise ValueError(f"{where}: size does not match replacement payload")
    replacement_sha = record["replacement_sha256"]
    if not isinstance(replacement_sha, str) or not DIGEST_RE.fullmatch(replacement_sha):
        raise ValueError(f"{where}: invalid replacement sha256")


def parse_catalog(export: Export, rows: list[dict]) -> list[dict] | None:
    if not export.has(CATALOG):
        return None
    raw = export.read(CATALOG)
    try:
        document = json.loads(read_utf8(raw, CATALOG), object_pairs_hook=catalog_object)
    except json.JSONDecodeError as exc:
        raise ValueError(f"{CATALOG}: {exc}") from exc
    if not isinstance(document, dict) or set(document) != CATALOG_KEYS:
        raise ValueError(f"{CATALOG}: expected v1 catalog fields")
    if type(document["version"]) is not int or document["version"] != 1:
        raise ValueError(f"{CATALOG}: unsupported version {document['version']!r}")
    if document["disc"] != "SLUS_004.22":
        raise ValueError(f"{CATALOG}: expected disc SLUS_004.22")
    records = document["entries"]
    if not isinstance(records, list) or len(records) != len(rows):
        raise ValueError(f"{CATALOG}: entries must match {MANIFEST} rows")
    for index, (record, row) in enumerate(zip(records, rows)):
        _validate_catalog_record(index, record, row)
    return records


def read_table(stream: BinaryIO, archive: str, length: int) -> list[dict]:
    table = stream.read(SECTOR)
    if len(table) != SECTOR or length % SECTOR:
        raise ValueError(f"{archive}: EMI size is not sector aligned")
    count, _version, magic = HEADER.unpack_from(table)
    if magic != b"MATH_TBL" or count > MAX_SLOTS:
        raise ValueError(f"{archive}: invalid EMI table")
    slots = []
    offset = SECTOR
    for index in range(count):
        size, address, _first, kind, _unknown = ENTRY.unpack_from(
            table, HEADER.size + index * ENTRY.size
        )
        if offset + size > length:
            raise ValueError(f"{archive}: EMI entry {index} is truncated")
        slots.append({"offset": offset, "size": size, "type": kind, "address": address})
        offset += size + (-size) % SECTOR
    return slots


def copy_slot(
    original: BinaryIO,
    payload: BinaryIO,
    out: BinaryIO,
    slot: dict,
    row: dict,
    record: dict | None,
) -> None:
    if record is not None:
        for key in ("size", "type", "address"):
            if record[key] != slot[key]:
                raise ValueError(f"{CATALOG}: {key} differs from original slot")

    original.seek(slot["offset"])
    before = hashlib.sha256()
    after = hashlib.sha256()
    remaining = slot["size"]
    while remaining:
        size = min(remaining, 64 * 1024)
        src = original.read(size)
        dst = payload.read(size)
        if len(src) != size:
            raise ValueError("truncated original slot")
        if len(dst) != size:
            raise ValueError("replacement size differs from original slot size")
        before.update(src)
        after.update(dst)
        out.write(dst)
        remaining -= size
    if payload.read(1):
        raise ValueError("replacement size differs from original slot size")
    if row["sha256"] != before.hexdigest():
        raise ValueError("original sha256 differs from manifest")
    if record is not None and record["replacement_sha256"] != after.hexdigest():
        raise ValueError("replacement sha256 does not match payload")


def stage_entries(
    disc: Path,
    export: Export,
    staging: Path,
    rows: list[dict],
    records: list[dict] | None,
) -> None:
    root = disc.resolve()
    if not root.is_dir():
        raise ValueError(f"{disc}: extracted disc directory not found")
    groups: dict[str, list[int]] = {}
    for index, row in enumerate(rows):
        if not export.has(row["file"]):
            raise ValueError(f"{row['file']}: missing from export")
        groups.setdefault(row["archive"], []).append(index)

    available = ARCHIVE_BUDGET
    for archive, indices in groups.items():
        path = (root / archive).resolve()
        if not path.is_relative_to(root) or not path.is_file():
            raise ValueError(f"missing extracted disc archive {archive}")
        directory = staging / "emi" / archive.lower()
        directory.mkdir(parents=True)
        with path.open("rb") as original:
            length = os.fstat(original.fileno()).st_size
            available -= length
            if available < 0:
                raise ValueError(f"{archive}: exceeds staged archive size budget")
            slots = read_table(original, archive, length)
            for index in indices:
                row = rows[index]
                slot = row["entry"]
                if slot >= len(slots):
                    raise ValueError(
                        f"{MANIFEST} row {index}: entry out of range for {archive}"
                    )
                record = records[index] if records is not None else None
                with (
                    export.open(row["file"]) as replacement,
                    (directory / f"{slot}.bin").open("xb") as target,
                ):
                    try:
                        copy_slot(
                            original, replacement, target, slots[slot], row, record
                        )
                    except ValueError as exc:
                        raise ValueError(f"{archive} entry {slot}: {exc}") from exc


def check_paths(source: Path, out: Path, disc: Path) -> None:
    if out.exists() or out.is_symlink():
        raise ValueError(f"{out}: output already exists")
    resolved = out.resolve()
    for label, path in (("export", source), ("extracted disc", disc)):
        root = path.resolve()
        if resolved == root or resolved.is_relative_to(root):
            raise ValueError(f"{out}: output must be outside the {label}")


def manifest_text(mod_id: str) -> str:
    return (
        "[pack]\n"
        f"id = {json.dumps(mod_id)}\n"
        'version = "1.0.0"\n'
        'requires_sdk = "1.0.0"\n'
        'type = "mod"\n'
    )


def convert(source: Path, out: Path, mod_id: str, disc: Path) -> int:
    if not isinstance(mod_id, str) or not ID_RE.fullmatch(mod_id) or ".." in mod_id:
        raise ValueError(f"invalid pack id {mod_id!r}")
    check_paths(source, out, disc)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=f".{out.name}.", dir=out.parent) as temp:
        staging = Path(temp) / "pack"
        with nullcontext() if source.is_dir() else zipfile.ZipFile(source) as archive:
            export = Export(source, archive)
            rows = parse_manifest(export)
            records = parse_catalog(export, rows)
            stage_entries(disc, export, staging, rows, records)
        (staging / "pack.toml").write_text(
            manifest_text(mod_id), encoding="utf-8", newline="\n"
        )
        staging.rename(out)
    return len(rows)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Field pack export ZIP or directory")
    parser.add_argument(
        "--out", type=Path, required=True, help="New OpenBOF pack directory"
    )
    parser.add_argument(
        "--id", "--mod-id", dest="mod_id", required=True, help="Pack id for pack.toml"
    )
    parser.add_argument(
        "--disc",
        type=Path,
        required=True,
        help="Extracted USA disc tree containing BIN/...EMI for original-slot validation",
    )
    args = parser.parse_args()
    try:
        count = convert(args.source, args.out, args.mod_id, args.disc)
    except (
        OSError,
        ValueError,
        NotImplementedError,
        struct.error,
        zipfile.BadZipFile,
    ) as error:
        parser.error(str(error))
    print(f"Created {args.out} with {count} EMI overrides")


if __name__ == "__main__":
    main()
