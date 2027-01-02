#!/usr/bin/env python3
"""Relocation and cleanliness checks for tools/package_linux.py."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package_linux as packager

ROOT = Path(__file__).resolve().parents[2]
PREBUILT = "OPENBOF_TEST_BUILD" in os.environ
GAME_MODULE = os.environ.get(
    "OPENBOF_TEST_GAME", str(ROOT / "build/linux-release/lib/game.so")
)
GAME_BUILD = Path(os.environ.get("OPENBOF_TEST_BUILD", Path(GAME_MODULE).parent.parent))


def _is_elf(path: Path) -> bool:
    with path.open("rb") as handle:
        return handle.read(4) == b"\x7fELF"


def _patchelf() -> str:
    return shutil.which("patchelf") or str(Path.home() / ".local/bin/patchelf")


class PackageLinuxTest(unittest.TestCase):
    def _assert_file_metadata(self, path: Path, entry: dict) -> None:
        self.assertEqual(path.stat().st_size, entry["size"], path)
        with path.open("rb") as handle:
            digest = hashlib.file_digest(handle, "sha256")
        self.assertEqual(digest.hexdigest(), entry["sha256"], path)

    def _assert_manifest(self, output: Path, required: set[str]) -> None:
        manifest = json.loads((output / "manifest.json").read_bytes())
        self.assertEqual(manifest["game_included"], bool(GAME_MODULE))
        recorded = {entry["path"]: entry for entry in manifest["files"]}
        if GAME_MODULE:
            required = required | {
                "lib/libexternal_game.so",
                "lib/libexternal_game_cpp.so",
            }
            with (output / "packs/catalog.toml").open("rb") as source:
                catalog = tomllib.load(source)
            for pack in ["base", *(entry["url"] for entry in catalog["packs"])]:
                self.assertIn(f"packs/{pack}/pack.toml", recorded)
        else:
            self.assertFalse((output / "packs").exists())
            self.assertIn("example/game.c", recorded)
            self.assertIn("example/game.cpp", recorded)

        actual = {
            path.relative_to(output).as_posix(): path
            for path in output.rglob("*")
            if path.is_file() and path.name != "manifest.json"
        }
        self.assertEqual(set(recorded), set(actual))
        self.assertEqual(
            {name for name in actual if name.startswith(("bin/", "lib/"))}, required
        )
        for rel, path in actual.items():
            self._assert_file_metadata(path, recorded[rel])
            if not _is_elf(path):
                text = path.read_text(encoding="utf-8", errors="replace")
                self.assertNotIn(str(ROOT), text, rel)
                self.assertNotIn(str(output.parent), text, rel)

    def test_relocated_game_bundle_runs_offline(self) -> None:
        required = {
            "bin/host_headless",
            "lib/libengine_core.so",
            "lib/libengine_sim.so",
        }
        if GAME_MODULE:
            required.update(
                {
                    "bin/openbof",
                    "bin/openbof-launcher",
                    f"lib/{Path(GAME_MODULE).name}",
                    "lib/bof3_importer.so",
                }
            )
        if not PREBUILT and not all((GAME_BUILD / name).is_file() for name in required):
            self.skipTest("build the Linux game and both hosts first")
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
                "--prebuilt",
            ]
            if GAME_MODULE:
                cmd.append("--game")
            proc = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)

            self._assert_manifest(output, required)
            for folder, expected in (("bin", "$ORIGIN/../lib"), ("lib", "$ORIGIN")):
                for path in (output / folder).iterdir():
                    rpath = subprocess.check_output(
                        [patchelf, "--print-rpath", path], text=True
                    )
                    self.assertEqual(rpath.strip(), expected, path.name)

            help_text = subprocess.check_output(
                [output / "bin/host_headless", "--help"],
                cwd=output,
                text=True,
                stderr=subprocess.STDOUT,
            )
            self.assertIn("Usage:", help_text)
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
                self._assert_file_metadata(debug_file, entry)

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
