"""Focused tests for the Studio EMI export converter."""

import hashlib
import io
import json
import struct
import sys
import tempfile
import unittest
import warnings
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import studio_pack

ARCHIVE = "BIN/WORLD00/AREA024.EMI"
FILE = "assets/entries/bin/world00/area024.emi/13.bin"
ORIGINAL = bytes((index * 13 + 7) % 256 for index in range(96))
REPLACEMENT = bytes((index * 7 + 3) % 256 for index in range(96))
ADDRESS = 2148548608
SECTOR = 0x800


def sha(data):
    return hashlib.sha256(data).hexdigest()


def emi(original=ORIGINAL, *, kind=0, address=ADDRESS, count=14, slot=13):
    entries = [(0, 0, b"") for _ in range(count)]
    if slot < count:
        entries[slot] = (kind, address, original)
    table = bytearray(struct.pack("<II8s", count, 1, b"MATH_TBL"))
    body = bytearray()
    for file_type, argument, payload in entries:
        table += struct.pack(
            "<II4sHH",
            len(payload),
            argument,
            payload[:4].ljust(4, b"\0"),
            file_type,
            0x2E2E,
        )
        body += payload + b"_" * (-len(payload) % SECTOR)
    table += b"." * (SECTOR - len(table))
    return bytes(table + body)


def manifest(rows):
    return "".join(
        "[[entries]]\n"
        f"archive = {json.dumps(row['archive'])}\n"
        f"entry = {row['entry']}\n"
        f"sha256 = {json.dumps(row['sha256'])}\n"
        f"file = {json.dumps(row['file'])}\n"
        for row in rows
    )


class StudioPackTest(unittest.TestCase):
    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.addCleanup(self.tempdir.cleanup)
        self.root = Path(self.tempdir.name)

    def row(self, **overrides):
        row = {"archive": ARCHIVE, "entry": 13, "sha256": sha(ORIGINAL), "file": FILE}
        row.update(overrides)
        return row

    def record(self, row, payload=REPLACEMENT, **overrides):
        record = {
            "archive": row["archive"].lower(),
            "entry": row["entry"],
            "type": 0,
            "address": ADDRESS,
            "size": len(ORIGINAL),
            "sha256": row["sha256"],
            "replacement_size": len(payload),
            "replacement_sha256": sha(payload),
            "file": row["file"],
        }
        record.update(overrides)
        return record

    def files(
        self, *, rows=None, catalog=True, record_overrides=None, payload=REPLACEMENT
    ):
        rows = rows if rows is not None else [self.row()]
        files = {FILE: payload, "assets/entries.toml": manifest(rows).encode()}
        if catalog:
            records = [
                self.record(row, payload, **(record_overrides or {})) for row in rows
            ]
            files["assets/catalog.json"] = json.dumps(
                {"version": 1, "disc": "SLUS_004.22", "entries": records}
            ).encode()
        return files

    def write(self, files, *, zipped=False, root=None):
        base = self.root if root is None else root
        if zipped:
            source = base / "export.pk4"
            with zipfile.ZipFile(source, "w") as archive:
                for name, content in files.items():
                    archive.writestr(name, content)
            return source
        source = base / "export"
        for name, content in files.items():
            target = source / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
        return source

    def write_disc_archive(self, archive=ARCHIVE, data=None, **kwargs):
        root = self.root / "disc"
        path = root / archive
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(emi(**kwargs) if data is None else data)
        return root

    def run_cli(self, *argv):
        stdout, stderr = io.StringIO(), io.StringIO()
        with (
            patch.object(sys, "argv", ["studio_pack.py", *map(str, argv)]),
            redirect_stdout(stdout),
            redirect_stderr(stderr),
        ):
            try:
                studio_pack.main()
            except SystemExit as exc:
                return exc.code, stdout.getvalue(), stderr.getvalue()
        return 0, stdout.getvalue(), stderr.getvalue()

    def assert_rejected(self, source, out, error, *extra):
        code, _, stderr = self.run_cli(source, "--out", out, "--id", "mod.test", *extra)
        self.assertEqual(code, 2)
        self.assertIn(error, stderr)
        self.assertFalse(out.exists())
        self.assertEqual(list(out.parent.glob(f".{out.name}.*")), [])

    def test_converts_directory_export_with_disc_and_catalog(self):
        files = self.files()
        files["assets/catalog.json"] = json.dumps(
            json.loads(files["assets/catalog.json"]), indent=2
        ).encode()
        source = self.write(files)
        disc = self.write_disc_archive()
        out = self.root / "pack"
        code, stdout, stderr = self.run_cli(
            source, "--out", out, "--id", "mod.studio", "--disc", disc
        )
        self.assertEqual(code, 0, stderr)
        self.assertIn("1 EMI overrides", stdout)
        self.assertEqual(
            tomllib.loads((out / "pack.toml").read_text()),
            {
                "pack": {
                    "id": "mod.studio",
                    "version": "1.0.0",
                    "requires_sdk": "1.0.0",
                    "type": "mod",
                }
            },
        )
        self.assertEqual(
            (out / "emi/bin/world00/area024.emi/13.bin").read_bytes(), REPLACEMENT
        )
        self.assertEqual(
            sorted(
                path.relative_to(out).as_posix()
                for path in out.rglob("*")
                if path.is_file()
            ),
            ["emi/bin/world00/area024.emi/13.bin", "pack.toml"],
        )
        self.assertEqual(list(self.root.glob(".pack.*")), [])

    def test_converts_zip_export_without_catalog(self):
        source = self.write(self.files(catalog=False), zipped=True)
        disc = self.write_disc_archive()
        out = self.root / "pack"
        code, _, stderr = self.run_cli(
            source, "--out", out, "--id", "mod.zip", "--disc", disc
        )
        self.assertEqual(code, 0, stderr)
        self.assertEqual(
            (out / "emi/bin/world00/area024.emi/13.bin").read_bytes(), REPLACEMENT
        )
        self.assertFalse((out / "assets").exists())

    def test_requires_source_disc_by_default(self):
        source = self.write(self.files())
        self.assert_rejected(source, self.root / "pack", "--disc")

    def test_converts_multiple_rows_and_archives(self):
        original = b"ORIG"
        replacement = b"EDIT"
        second = {
            "archive": "BIN/ETC/DEMO.EMI",
            "entry": 0,
            "sha256": sha(original),
            "file": "assets/entries/bin/etc/demo.emi/0.bin",
        }
        files = {
            FILE: REPLACEMENT,
            second["file"]: replacement,
            "assets/entries.toml": manifest([self.row(), second]).encode(),
        }
        source = self.write(files)
        disc = self.write_disc_archive()
        self.write_disc_archive(second["archive"], original=original, count=1, slot=0)
        out = self.root / "pack"
        code, stdout, stderr = self.run_cli(
            source, "--out", out, "--id", "mod.multi", "--disc", disc
        )
        self.assertEqual(code, 0, stderr)
        self.assertIn("2 EMI overrides", stdout)
        self.assertEqual(
            (out / "emi/bin/world00/area024.emi/13.bin").read_bytes(), REPLACEMENT
        )
        self.assertEqual((out / "emi/bin/etc/demo.emi/0.bin").read_bytes(), replacement)

    def test_rejects_wrong_disc_and_catalog_metadata(self):
        disc = self.write_disc_archive()
        cases = [
            (
                "manifest sha",
                self.files(rows=[self.row(sha256=sha(b"other"))]),
                "original sha256 differs",
            ),
            (
                "catalog type",
                self.files(record_overrides={"type": 3}),
                "type differs",
            ),
            (
                "catalog address",
                self.files(record_overrides={"address": ADDRESS + 1}),
                "address differs",
            ),
            (
                "catalog size",
                self.files(record_overrides={"size": len(ORIGINAL) - 1}),
                "size does not match",
            ),
            (
                "replacement sha",
                self.files(record_overrides={"replacement_sha256": "0" * 64}),
                "replacement sha256 does not match",
            ),
            (
                "catalog row",
                self.files(record_overrides={"archive": ARCHIVE}),
                "does not match assets/entries.toml",
            ),
            (
                "replacement size",
                {
                    "assets/entries.toml": manifest([self.row()]).encode(),
                    FILE: REPLACEMENT[:-1],
                },
                "replacement size differs",
            ),
        ]
        for index, (label, files, error) in enumerate(cases):
            with self.subTest(label=label):
                case_root = self.root / f"case{index}"
                case_root.mkdir()
                source = case_root / "export"
                for name, content in files.items():
                    target = source / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(content)
                self.assert_rejected(source, case_root / "pack", error, "--disc", disc)

    def test_rejects_ambiguous_catalog_and_oversize_inputs(self):
        disc = self.write_disc_archive()
        files = self.files()
        out = self.root / "pack"
        source = self.write(files, zipped=True)
        for limit, error in [
            ("DOCUMENT_LIMIT", "document exceeds"),
            ("ARCHIVE_BUDGET", "archive size budget"),
        ]:
            with self.subTest(limit=limit), patch.object(studio_pack, limit, 32):
                self.assert_rejected(source, out, error, "--disc", disc)

        files["assets/catalog.json"] = (
            b'{"version":1,' + files["assets/catalog.json"][1:]
        )
        source = self.write(files, zipped=True)
        self.assert_rejected(source, out, "duplicate JSON field", "--disc", disc)

    def test_streams_only_the_selected_slot_and_rejects_surplus_bytes(self):
        data = bytes(range(251)) * 550
        row = self.row(sha256=sha(data))
        disc = self.write_disc_archive(original=data)
        replacement = data[::-1]
        source = self.write(
            self.files(catalog=False, rows=[row], payload=replacement), zipped=True
        )
        out = self.root / "pack"
        with patch.object(
            Path, "read_bytes", side_effect=AssertionError("whole-file read")
        ):
            self.assertEqual(studio_pack.convert(source, out, "test.mod", disc), 1)
        self.assertEqual(
            (out / "emi/bin/world00/area024.emi/13.bin").read_bytes(), replacement
        )
        source = self.write(
            self.files(catalog=False, rows=[row], payload=replacement + b"!"),
            zipped=True,
        )
        self.assert_rejected(
            source, self.root / "pack-long", "replacement size differs", "--disc", disc
        )

    def test_rejects_invalid_catalog_shape(self):
        disc = self.write_disc_archive()
        for label, mutate, error in [
            ("version", lambda doc: doc.update(version=2), "unsupported version"),
            ("disc", lambda doc: doc.update(disc="SLUS_999.99"), "expected disc"),
            ("extra", lambda doc: doc.update(extra=1), "expected v1 catalog fields"),
            ("rows", lambda doc: doc.update(entries=[]), "must match"),
            (
                "record",
                lambda doc: doc["entries"][0].update(extra=1),
                "expected fields",
            ),
        ]:
            with self.subTest(label=label):
                case_root = self.root / f"catalog-{label}"
                source = self.write(self.files(catalog=False), root=case_root)
                doc = json.loads(self.files()["assets/catalog.json"])
                mutate(doc)
                (source / "assets/catalog.json").write_bytes(json.dumps(doc).encode())
                self.assert_rejected(source, case_root / "pack", error, "--disc", disc)

    def test_rejects_duplicate_and_unsafe_paths(self):
        duplicate_target = [
            self.row(),
            self.row(file="assets/entries/other.bin"),
        ]
        duplicate_file = [
            self.row(),
            self.row(entry=12, archive="BIN/ETC/DEMO.EMI"),
        ]
        cases = [
            (
                "duplicate target",
                {
                    "assets/entries.toml": manifest(duplicate_target).encode(),
                    FILE: REPLACEMENT,
                    "assets/entries/other.bin": REPLACEMENT,
                },
                "duplicate",
            ),
            (
                "duplicate file",
                {
                    "assets/entries.toml": manifest(duplicate_file).encode(),
                    FILE: REPLACEMENT,
                },
                "duplicate",
            ),
            (
                "parent traversal",
                self.files(rows=[self.row(file="../escape.bin")]),
                "invalid canonical relative path",
            ),
            (
                "absolute path",
                self.files(rows=[self.row(file="/tmp/escape.bin")]),
                "invalid canonical relative path",
            ),
            (
                "nested traversal",
                self.files(rows=[self.row(file="assets/entries/../13.bin")]),
                "invalid canonical relative path",
            ),
            (
                "backslash",
                self.files(rows=[self.row(file="assets\\entries\\13.bin")]),
                "invalid relative path",
            ),
            (
                "archive case",
                self.files(rows=[self.row(archive=ARCHIVE.lower())]),
                "invalid canonical archive",
            ),
            (
                "missing payload",
                {"assets/entries.toml": manifest([self.row()]).encode()},
                "missing from export",
            ),
        ]
        for label, files, error in cases:
            with self.subTest(label=label):
                case_root = self.root / f"paths-{label.replace(' ', '-')}"
                source = case_root / "export"
                for name, content in files.items():
                    target = source / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(content)
                disc = case_root / "disc"
                disc.mkdir()
                self.assert_rejected(source, case_root / "pack", error, "--disc", disc)

    def test_rejects_zip_traversal_and_duplicates(self):
        source = self.root / "unsafe.pk4"
        with zipfile.ZipFile(source, "w") as archive:
            archive.writestr("../escape", b"x")
        disc = self.root / "empty-disc"
        disc.mkdir()
        self.assert_rejected(
            source,
            self.root / "pack-a",
            "invalid canonical relative path",
            "--disc",
            disc,
        )

        duplicate = self.root / "duplicate.pk4"
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(duplicate, "w") as archive:
                archive.writestr("assets/entries.toml", b"[[entries]]\n")
                archive.writestr("assets/entries.toml", b"[[entries]]\n")
        self.assert_rejected(
            duplicate, self.root / "pack-b", "duplicate ZIP member", "--disc", disc
        )

    def test_output_must_be_new_and_outside_inputs(self):
        source = self.write(self.files())
        disc = self.write_disc_archive()
        existing = self.root / "existing"
        existing.mkdir()
        (existing / "keep.txt").write_text("keep")
        code, _, stderr = self.run_cli(
            source, "--out", existing, "--id", "mod.test", "--disc", disc
        )
        self.assertEqual(code, 2)
        self.assertIn("output already exists", stderr)
        self.assertEqual((existing / "keep.txt").read_text(), "keep")
        self.assertFalse((existing / "pack.toml").exists())

        for label, out, error in [
            ("inside source", source / "pack", "outside the export"),
            ("inside disc", disc / "pack", "outside the extracted disc"),
        ]:
            with self.subTest(label=label):
                code, _, stderr = self.run_cli(
                    source, "--out", out, "--id", "mod.test", "--disc", disc
                )
                self.assertEqual(code, 2)
                self.assertIn(error, stderr)
                self.assertFalse(out.exists())

    def test_rejects_bad_id_missing_archive_and_bad_slots(self):
        source = self.write(self.files(catalog=False))
        out = self.root / "pack-id"
        disc = self.write_disc_archive()
        code, _, stderr = self.run_cli(
            source, "--out", out, "--id", "bad id", "--disc", disc
        )
        self.assertEqual(code, 2)
        self.assertIn("invalid pack id", stderr)
        self.assertFalse(out.exists())

        missing_disc = self.root / "empty-disc"
        missing_disc.mkdir()
        self.assert_rejected(
            source,
            self.root / "pack-missing",
            "missing extracted disc archive",
            "--disc",
            missing_disc,
        )

        short_disc = self.root / "short-disc"
        (short_disc / ARCHIVE).parent.mkdir(parents=True)
        (short_disc / ARCHIVE).write_bytes(emi(count=13))
        self.assert_rejected(
            source, self.root / "pack-slot", "entry out of range", "--disc", short_disc
        )

        bad_disc = self.root / "bad-disc"
        (bad_disc / ARCHIVE).parent.mkdir(parents=True)
        (bad_disc / ARCHIVE).write_bytes(b"x" * SECTOR)
        self.assert_rejected(
            source, self.root / "pack-table", "invalid EMI table", "--disc", bad_disc
        )


if __name__ == "__main__":
    unittest.main()
