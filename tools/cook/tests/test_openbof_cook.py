#!/usr/bin/env python3
"""Unit tests for OpenBOF3 deterministic asset cooker (tools/cook/openbof_cook.py)."""

from __future__ import annotations

import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import openbof_cook as cooker


def make_valid_png(width: int = 2, height: int = 2) -> bytes:
    """Builds a minimal valid RGBA8 PNG image."""

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    raw_scanlines = b"".join(
        b"\x00" + (b"\xff\x00\x80\xff" * width) for _ in range(height)
    )
    idat = zlib.compress(raw_scanlines)
    return (
        cooker.PNG_SIGNATURE
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", idat)
        + chunk(b"IEND", b"")
    )


def make_valid_ktx2(width: int = 4, height: int = 4) -> bytes:
    """Builds a minimal valid uncompressed RGBA8 KTX2 texture."""
    pixels = b"\xff\x00\x80\xff" * (width * height)
    header = (
        cooker.KTX2_SIGNATURE
        + struct.pack("<IIIIIIIII", 37, 1, width, height, 0, 0, 1, 1, 0)
        + b"\x00" * 32
    )
    level_index = struct.pack("<QQQ", 80 + 24, len(pixels), len(pixels))
    return header + level_index + pixels


def make_valid_wav(
    sample_rate: int = 22050, channels: int = 1, frames: int = 32
) -> bytes:
    """Builds a minimal valid 16-bit PCM WAV file."""
    bits = 16
    block_align = channels * (bits // 8)
    byte_rate = sample_rate * block_align
    pcm = struct.pack(
        "<" + ("h" * (frames * channels)), *([1200] * (frames * channels))
    )
    fmt = struct.pack("<HHIIHH", 1, channels, sample_rate, byte_rate, block_align, bits)
    body = (
        b"WAVE"
        + b"fmt "
        + struct.pack("<I", len(fmt))
        + fmt
        + b"data"
        + struct.pack("<I", len(pcm))
        + pcm
    )
    return b"RIFF" + struct.pack("<I", len(body)) + body


def make_valid_ogg(codec_header: bytes = b"\x01vorbis\x00\x00\x00\x00") -> bytes:
    """Builds a minimal valid single-page OggS container."""
    seg_table = bytes([len(codec_header)])
    header = (
        b"OggS"
        + bytes([0, 2])  # version=0, BOS flag
        + struct.pack("<QIII", 0, 1, 0, 0)
        + bytes([1])
        + seg_table
    )
    return header + codec_header


def build_sample_mod(root: Path) -> None:
    (root / "data").mkdir(parents=True, exist_ok=True)
    (root / "locales").mkdir(parents=True, exist_ok=True)
    (root / "assets" / "textures").mkdir(parents=True, exist_ok=True)
    (root / "assets" / "audio").mkdir(parents=True, exist_ok=True)
    (root / "scripts").mkdir(parents=True, exist_ok=True)

    (root / "pack.toml").write_text(
        '[pack]\nid = "sample.pack"\nversion = "1.2.0"\nrequires_sdk = "1.0.0"\ntype = "base"\n',
        encoding="utf-8",
    )
    (root / "data" / "core.toml").write_text(
        """
[[item]]
id = "herb"
name = "Healing Herb"
price = 10
consumable = true

[[skill]]
id = "flare"
name = "Flare"
ap_cost = 5
power = 35.0

[[enemy]]
id = "slime"
name = "Slime"
hp = 45
skills = ["flare"]
drops = ["herb"]

[[formation]]
id = "slime_pair"
name = "Slime Pair"
enemies = ["slime", "slime"]
weight = 3

[[area]]
id = "meadow"
name = "Green Meadow"
formations = ["slime_pair"]
encounter_rate = 0.15

[[quest]]
id = "first_hunt"
name = "First Hunt"
reward_items = ["herb"]
reward_exp = 100

[[recipe]]
id = "double_herb"
name = "Concentrated Herb"
ingredients = ["herb", "herb"]
result = "herb"
result_count = 1
""",
        encoding="utf-8",
    )
    (root / "locales" / "en.toml").write_text(
        '[ui]\ngreeting = "Welcome"\n', encoding="utf-8"
    )
    (root / "assets" / "textures" / "hero.png").write_bytes(make_valid_png(4, 4))
    (root / "assets" / "textures" / "hero.ktx2").write_bytes(make_valid_ktx2(4, 4))
    (root / "assets" / "audio" / "hit.wav").write_bytes(make_valid_wav())
    (root / "assets" / "audio" / "bgm.ogg").write_bytes(make_valid_ogg())
    (root / "scripts" / "data.luau").write_text(
        'data.extend({ { type = "item", id = "luau_gem", name = "Gem", price = 50 } })\n',
        encoding="utf-8",
    )
    (root / "scripts" / "control.luau").write_text(
        'saves.set("ready", "1")\n',
        encoding="utf-8",
    )


class TestOpenBofCook(unittest.TestCase):
    def test_recook_keeps_mounted_and_failed_generations_intact(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "mod"
            build_sample_mod(src)
            pack = root / "live.pk4"
            cooker.cook_pack(src, pack)
            previous = pack.read_bytes()
            (src / "assets/textures/hero.png").write_bytes(make_valid_png(13, 9))
            with (
                mock.patch.object(
                    cooker.os, "fsync", side_effect=OSError("write interrupted")
                ),
                self.assertRaisesRegex(OSError, "write interrupted"),
            ):
                cooker.cook_pack(src, pack)
            self.assertEqual(pack.read_bytes(), previous)
            self.assertEqual(set(root.iterdir()), {src, pack})

            with pack.open("rb") as mounted:
                cooker.cook_pack(src, pack)
                self.assertEqual(mounted.read(), previous)
            self.assertNotEqual(pack.read_bytes(), previous)
            cooker.verify_pack(pack)

    def test_round_trip_cook_verify_extract_and_determinism(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_cook_rt_") as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "src_mod"
            build_sample_mod(src)

            pk4_a = tmp_path / "out_a.pk4"
            pk4_b = tmp_path / "out_b.pk4"
            manifest_sidecar = tmp_path / "manifest.json"

            m1 = cooker.cook_pack(
                src, pk4_a, strict_refs=True, emit_manifest=manifest_sidecar
            )
            self.assertTrue(pk4_a.is_file())
            self.assertTrue(manifest_sidecar.is_file())
            self.assertEqual(m1["pack"]["id"], "sample.pack")
            self.assertEqual(m1["prototype_counts"]["item"], 1)
            self.assertEqual(m1["prototype_counts"]["recipe"], 1)

            # Mutate file mtimes and cook again: output .pk4 must be byte-for-byte identical!
            os.utime(src / "pack.toml", (1700000000, 1700000000))
            os.utime(src / "assets" / "textures" / "hero.png", (1700001234, 1700001234))
            m2 = cooker.cook_pack(src, pk4_b, strict_refs=True)
            self.assertEqual(pk4_a.read_bytes(), pk4_b.read_bytes())
            self.assertEqual(m1["pack_sha256"], m2["pack_sha256"])

            # Verify PNG & OGG are stored uncompressed while TOML/WAV/Luau are deflated.
            by_path = {e["path"]: e for e in m1["entries"]}
            self.assertEqual(
                by_path["assets/textures/hero.png"]["compression"], "store"
            )
            self.assertEqual(by_path["assets/textures/hero.png"]["meta"]["width"], 4)
            self.assertEqual(
                by_path["assets/textures/hero.ktx2"]["compression"], "store"
            )
            self.assertEqual(by_path["assets/textures/hero.ktx2"]["meta"]["width"], 4)
            self.assertEqual(
                by_path["assets/textures/hero.ktx2"]["meta"]["vk_format"], 37
            )
            self.assertEqual(by_path["assets/audio/bgm.ogg"]["compression"], "store")
            self.assertEqual(by_path["assets/audio/bgm.ogg"]["meta"]["codec"], "vorbis")
            self.assertEqual(by_path["assets/audio/hit.wav"]["compression"], "deflate")
            self.assertEqual(
                by_path["assets/audio/hit.wav"]["meta"]["sample_rate"], 22050
            )
            self.assertEqual(by_path["data/core.toml"]["compression"], "deflate")

            # Verify archive & inspect summary.
            verified = cooker.verify_pack(pk4_a)
            self.assertEqual(verified["pack_sha256"], m1["pack_sha256"])
            summary = cooker.inspect_pack(pk4_a)
            self.assertEqual(summary["entry_count"], len(m1["entries"]))

            # Round-trip extract -> re-cook produces identical pack_sha256 and archive bytes!
            unpacked = tmp_path / "unpacked"
            cooker.extract_pack(pk4_a, unpacked, verify=True)
            pk4_c = tmp_path / "recooked.pk4"
            m3 = cooker.cook_pack(unpacked, pk4_c, strict_refs=True)
            self.assertEqual(m3["pack_sha256"], m1["pack_sha256"])
            self.assertEqual(pk4_a.read_bytes(), pk4_c.read_bytes())

    def test_tamper_detection_fails_sha256_verify(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_cook_tamper_") as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "mod"
            build_sample_mod(src)
            pk4 = tmp_path / "mod.pk4"
            cooker.cook_pack(src, pk4, strict_refs=True)

            # Tamper with scripts/control.luau inside the zip while keeping original cook_manifest.json.
            tampered = tmp_path / "tampered.pk4"
            with (
                zipfile.ZipFile(pk4, "r") as zin,
                zipfile.ZipFile(tampered, "w") as zout,
            ):
                for info in zin.infolist():
                    data = zin.read(info.filename)
                    if info.filename == "scripts/control.luau":
                        data = b'saves.set("ready", "9")\n'
                    zout.writestr(info, data)

            with self.assertRaises(cooker.CookError) as ctx:
                cooker.verify_pack(tampered)
            self.assertIn("SHA-256 mismatch", str(ctx.exception))

    def test_invalid_assets_and_schemas_rejected(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_cook_bad_") as tmp:
            tmp_path = Path(tmp)

            # 1. Corrupt PNG CRC rejected
            src_png = tmp_path / "bad_png"
            build_sample_mod(src_png)
            bad_png = bytearray(make_valid_png())
            bad_png[-1] ^= 0xFF
            (src_png / "assets" / "textures" / "hero.png").write_bytes(bytes(bad_png))
            with self.assertRaises(cooker.CookError) as ctx1:
                cooker.cook_pack(src_png, validate_only=True)
            self.assertIn("CRC32", str(ctx1.exception))

            # 2. Invalid WAV rejected
            src_wav = tmp_path / "bad_wav"
            build_sample_mod(src_wav)
            (src_wav / "assets" / "audio" / "hit.wav").write_bytes(b"NOT_A_WAV_FILE")
            with self.assertRaises(cooker.CookError) as ctx2:
                cooker.cook_pack(src_wav, validate_only=True)
            self.assertIn("RIFF/WAVE", str(ctx2.exception))

            # 3. Invalid OGG rejected
            src_ogg = tmp_path / "bad_ogg"
            build_sample_mod(src_ogg)
            (src_ogg / "assets" / "audio" / "bgm.ogg").write_bytes(
                b"BAD_OGG_HEADER_BYTES_1234567890"
            )
            with self.assertRaises(cooker.CookError) as ctx3:
                cooker.cook_pack(src_ogg, validate_only=True)
            self.assertIn("OggS", str(ctx3.exception))

            # 4. Broken prototype cross-reference rejected under strict_refs
            src_ref = tmp_path / "bad_ref"
            build_sample_mod(src_ref)
            (src_ref / "data" / "broken.toml").write_text(
                '[[formation]]\nid = "ghost_squad"\nname = "Ghost"\nenemies = ["nonexistent_enemy"]\n',
                encoding="utf-8",
            )
            with self.assertRaises(cooker.CookError) as ctx4:
                cooker.cook_pack(src_ref, validate_only=True, strict_refs=True)
            self.assertIn("unresolved reference", str(ctx4.exception))

            # 5. Path traversal require in Luau rejected
            src_luau = tmp_path / "bad_luau"
            build_sample_mod(src_luau)
            (src_luau / "scripts" / "control.luau").write_text(
                'require("../../etc/passwd")\n',
                encoding="utf-8",
            )
            with self.assertRaises(cooker.CookError) as ctx5:
                cooker.cook_pack(src_luau, validate_only=True)
            self.assertIn("path traversal", str(ctx5.exception))

            # 6. Invalid KTX2 rejected
            src_ktx2 = tmp_path / "bad_ktx2"
            build_sample_mod(src_ktx2)
            (src_ktx2 / "assets" / "textures" / "hero.ktx2").write_bytes(b"NOT_KTX2")
            with self.assertRaises(cooker.CookError) as ctx6:
                cooker.cook_pack(src_ktx2, validate_only=True)
            self.assertIn("KTX2", str(ctx6.exception))

    def test_cli_end_to_end_and_mod_toml_normalization(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_cook_cli_") as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "astral_style"
            build_sample_mod(src)
            # Rename pack.toml -> mod.toml to test mod.toml normalization.
            (src / "pack.toml").rename(src / "mod.toml")
            pk4 = tmp_path / "astral.pk4"

            script = Path(__file__).resolve().parents[1] / "openbof_cook.py"
            p_cook = subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "cook",
                    str(src),
                    "-o",
                    str(pk4),
                    "--json",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(p_cook.returncode, 0, p_cook.stderr)
            payload = json.loads(p_cook.stdout)
            self.assertEqual(payload["pack"]["id"], "sample.pack")
            self.assertIn("pack.toml", {e["path"] for e in payload["entries"]})

            p_verify = subprocess.run(
                [sys.executable, str(script), "verify", str(pk4)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(p_verify.returncode, 0, p_verify.stderr)
            self.assertIn("OK [sample.pack", p_verify.stdout)

            p_inspect = subprocess.run(
                [sys.executable, str(script), "inspect", str(pk4), "--json"],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(p_inspect.returncode, 0, p_inspect.stderr)
            insp = json.loads(p_inspect.stdout)
            self.assertEqual(
                insp["pack_sha256"],
                hashlib.sha256(
                    "".join(
                        f"{e['path']}:{e['sha256']}\n"
                        for e in sorted(payload["entries"], key=lambda x: x["path"])
                    ).encode("utf-8")
                ).hexdigest(),
            )


if __name__ == "__main__":
    unittest.main()
