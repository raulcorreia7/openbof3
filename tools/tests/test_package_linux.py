#!/usr/bin/env python3
"""Relocation and cleanliness checks for tools/package_linux.py."""

from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package_linux as packager

ROOT = Path(__file__).resolve().parents[2]
GAME_BUILD = ROOT / "build/linux-release"


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _is_elf(path: Path) -> bool:
    with path.open("rb") as handle:
        return handle.read(4) == b"\x7fELF"


def _patchelf() -> str:
    return shutil.which("patchelf") or str(Path.home() / ".local/bin/patchelf")


class PackageLinuxTest(unittest.TestCase):
    def test_relocated_game_bundle_runs_offline(self) -> None:
        required = (
            "bin/host_headless",
            "bin/openbof",
            "lib/game.so",
            "lib/bof3_importer.so",
        )
        if not all((GAME_BUILD / name).is_file() for name in required):
            self.skipTest("build the release preset with make bundle first")
        patchelf = _patchelf()
        if not Path(patchelf).is_file():
            self.skipTest("patchelf is missing")
        with tempfile.TemporaryDirectory(prefix="openbof-package-test-") as temp:
            temp_path = Path(temp)
            output = temp_path / "bundle"
            cmd = [
                sys.executable,
                "-B",
                str(ROOT / "tools/package_linux.py"),
                str(GAME_BUILD),
                str(output),
                "--game",
            ]
            proc = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)

            manifest = json.loads(
                (output / "manifest.json").read_text(encoding="utf-8")
            )
            self.assertTrue(manifest["game_included"])
            recorded = {entry["path"]: entry for entry in manifest["files"]}
            actual = {
                path.relative_to(output).as_posix()
                for path in output.rglob("*")
                if path.is_file() and path.name != "manifest.json"
            }
            self.assertEqual(set(recorded), actual)
            for path in output.rglob("*"):
                if not path.is_file() or path.name == "manifest.json":
                    continue
                rel = path.relative_to(output).as_posix()
                self.assertEqual(_sha256(path), recorded[rel]["sha256"], rel)
                self.assertEqual(path.stat().st_size, recorded[rel]["size"], rel)
                if not _is_elf(path):
                    text = path.read_text(encoding="utf-8", errors="replace")
                    self.assertNotIn(str(ROOT), text, rel)
                    self.assertNotIn(str(temp_path), text, rel)

            for name in (
                "bin/host_headless",
                "bin/openbof",
                "bin/openbof-launcher",
                "lib/game.so",
                "lib/bof3_importer.so",
                "lib/libexternal_game.so",
                "lib/libexternal_game_cpp.so",
            ):
                self.assertTrue((output / name).is_file(), name)

            for path in (output / "bin").iterdir():
                rpath = subprocess.run(
                    [patchelf, "--print-rpath", str(path)],
                    text=True,
                    capture_output=True,
                    check=True,
                ).stdout.strip()
                self.assertEqual(rpath, "$ORIGIN/../lib", path.name)
            for path in (output / "lib").iterdir():
                rpath = subprocess.run(
                    [patchelf, "--print-rpath", str(path)],
                    text=True,
                    capture_output=True,
                    check=True,
                ).stdout.strip()
                self.assertEqual(rpath, "$ORIGIN", path.name)

            again = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertNotEqual(again.returncode, 0)
            self.assertIn("already exists", again.stderr)

    def test_split_symbols_extracts_debug_links_and_sha256(self) -> None:
        objcopy = shutil.which("objcopy")
        readelf = shutil.which("readelf")
        compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not objcopy or not readelf or not compiler:
            self.skipTest("objcopy, readelf, or C compiler is missing")
        with tempfile.TemporaryDirectory(prefix="openbof-split-symbols-") as temp:
            stage = Path(temp) / "stage"
            (stage / "bin").mkdir(parents=True)
            (stage / "lib").mkdir(parents=True)

            src_exe = Path(temp) / "sample.c"
            src_exe.write_text(
                "int helper(int x) { return x + 1; }\nint main(void) { return helper(-1); }\n",
                encoding="utf-8",
            )
            src_lib = Path(temp) / "sample_lib.c"
            src_lib.write_text(
                "int add_two(int x) { return x + 2; }\n", encoding="utf-8"
            )

            exe = stage / "bin/sample_app"
            lib = stage / "lib/libsample.so"
            subprocess.run([compiler, "-g", str(src_exe), "-o", str(exe)], check=True)
            subprocess.run(
                [compiler, "-g", "-shared", "-fPIC", str(src_lib), "-o", str(lib)],
                check=True,
            )
            (stage / "bin/README.txt").write_text("not an elf\n", encoding="utf-8")

            packager.split_symbols(stage)

            manifest_path = stage / "symbols/symbols-sha256.json"
            self.assertTrue(manifest_path.is_file())
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            self.assertEqual(manifest["format"], 1)
            by_bin = {entry["binary"]: entry for entry in manifest["symbols"]}
            self.assertEqual(set(by_bin), {"bin/sample_app", "lib/libsample.so"})

            for rel_bin, entry in by_bin.items():
                binary = stage / rel_bin
                debug_file = stage / entry["debug"]
                self.assertTrue(debug_file.is_file(), entry["debug"])
                self.assertEqual(_sha256(debug_file), entry["sha256"], rel_bin)
                self.assertEqual(debug_file.stat().st_size, entry["size"], rel_bin)

                link = subprocess.run(
                    [readelf, "--debug-dump=links", str(binary)],
                    text=True,
                    capture_output=True,
                    check=True,
                ).stdout
                self.assertIn(debug_file.name, link, rel_bin)
                self.assertIn("CRC value:", link, rel_bin)

                sections = subprocess.run(
                    [readelf, "-S", str(binary)],
                    text=True,
                    capture_output=True,
                    check=True,
                ).stdout
                self.assertNotIn(".debug_info", sections, rel_bin)


if __name__ == "__main__":
    unittest.main()
