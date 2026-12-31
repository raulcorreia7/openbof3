#!/usr/bin/env python3
"""Retail-asset rejection checks for tools/check_release_assets.py."""

from __future__ import annotations

import io
import sys
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_release_assets as checker


def _zip_bytes(members: dict[str, bytes]) -> bytes:
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as archive:
        for name, data in members.items():
            archive.writestr(name, data)
    return buffer.getvalue()


class CheckReleaseAssetsTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[2] / "build"
        )
        self.root = Path(self._tmp.name) / "public"
        self.root.mkdir()

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def _write(self, rel: str, data: bytes) -> None:
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def test_clean_web_root_passes(self) -> None:
        self._write("index.html", b"<!doctype html>")
        self._write("host_web.wasm", b"\x00asm\x01\x00\x00\x00")
        self._write("sources.toml.example", b"schema = 1\n")
        self._write("shaders/present.frag.wgsl", b"@fragment fn main() {}")
        self.assertEqual(checker.verify_directory(self.root), [])
        self.assertEqual(checker.main([str(self.root)]), 0)

    def test_forbidden_names_are_rejected(self) -> None:
        for rel in (
            "disc/track01.BIN",
            "game.cue",
            "image.iso",
            "dump.img",
            "disc.chd",
            "card1.mcr",
            "sources.toml",
        ):
            self._write(rel, b"synthetic")
        hits = checker.verify_directory(self.root)
        self.assertEqual(len(hits), 7, hits)
        self.assertEqual(checker.main([str(self.root)]), 1)

    def test_retail_bytes_are_rejected_under_innocent_names(self) -> None:
        iso = bytearray(16 * 2048 + 8)
        iso[16 * 2048 : 16 * 2048 + 6] = checker.ISO9660_PVD
        self._write("a.dat", bytes(iso))
        self._write("b.dat", checker.CD_SECTOR_SYNC + b"\x00" * 64)
        self._write("c.dat", checker.PSX_EXE_MAGIC + b"\x00" * 64)
        self._write("d.dat", checker.CHD_MAGIC + b"\x00" * 64)
        self._write(
            "e.dat",
            checker.MEMORY_CARD_MAGIC + b"\x00" * (checker.MEMORY_CARD_BYTES - 2),
        )
        self.assertEqual(len(checker.verify_directory(self.root)), 5)

    def test_memory_card_magic_needs_card_size(self) -> None:
        self._write("notes.txt", b"MC is just text here")
        self.assertEqual(checker.verify_directory(self.root), [])

    def test_nested_pack_members_are_inspected(self) -> None:
        inner = _zip_bytes({"data/SLUS_011.68": checker.PSX_EXE_MAGIC + b"\x00" * 32})
        self._write(
            "mods/pack.pk4", _zip_bytes({"mod.toml": b"id = 'x'", "nested.zip": inner})
        )
        hits = checker.verify_directory(self.root)
        self.assertEqual(len(hits), 1, hits)
        self.assertIn("nested.zip!data/SLUS_011.68", hits[0])

    def test_tar_archive_members_are_inspected(self) -> None:
        archive_path = self.root.parent / "web.tar.gz"
        with tarfile.open(archive_path, "w:gz") as archive:
            payload = b"track"
            info = tarfile.TarInfo("public/disc.bin")
            info.size = len(payload)
            archive.addfile(info, io.BytesIO(payload))
        self.assertEqual(len(checker.verify_archive(archive_path)), 1)


if __name__ == "__main__":
    unittest.main()
