#!/usr/bin/env python3
"""Unit tests for tools/scaffold.py."""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SCAFFOLD = ROOT / "tools" / "scaffold.py"
LUAU_FILES_MOD = (
    "data.luau",
    "data-updates.luau",
    "data-final-fixes.luau",
    "control.luau",
)


def run_scaffold(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-B", str(SCAFFOLD), *args],
        capture_output=True,
        text=True,
        check=False,
    )


class TestScaffold(unittest.TestCase):
    def test_mod_generates_valid_two_stage_strict_pack(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_mod_test_") as tmp:
            out = Path(tmp) / "cool-mod"
            proc = run_scaffold(
                "mod", "cool-mod", "--out", str(out), "--author", 'Ada "Dev"'
            )
            self.assertEqual(proc.returncode, 0, proc.stderr)

            manifest_path = out / "pack.toml"
            self.assertTrue(manifest_path.is_file())
            manifest = tomllib.loads(manifest_path.read_text(encoding="utf-8"))
            self.assertIn("pack", manifest)
            pack = manifest["pack"]
            self.assertEqual(pack["id"], "mod.cool_mod")
            self.assertEqual(pack["version"], "0.1.0")
            self.assertEqual(pack["requires_sdk"], "1.0.0")
            self.assertEqual(pack["type"], "mod")
            self.assertEqual(pack["title"], "Cool Mod")
            self.assertEqual(pack["author"], 'Ada "Dev"')

            for rel in LUAU_FILES_MOD:
                path = out / rel
                self.assertTrue(path.is_file(), f"missing {rel}")
                text = path.read_text(encoding="utf-8")
                self.assertTrue(
                    text.startswith("--!strict\n"), f"{rel} missing --!strict"
                )
                self.assertNotRegex(text.lower(), r"\bbof3\b")

            readme = out / "README.md"
            self.assertTrue(readme.is_file())
            self.assertNotRegex(readme.read_text(encoding="utf-8").lower(), r"\bbof3\b")

    def test_mod_refuses_duplicate_and_allows_force_overwrite(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_mod_force_") as tmp:
            out = Path(tmp) / "my_mod"
            first = run_scaffold("mod", "my_mod", "--out", str(out))
            self.assertEqual(first.returncode, 0, first.stderr)

            sentinel = out / "sentinel.txt"
            sentinel.write_text("keep", encoding="utf-8")

            second = run_scaffold("mod", "my_mod", "--out", str(out))
            self.assertNotEqual(second.returncode, 0)
            self.assertTrue(sentinel.is_file())

            forced = run_scaffold("mod", "my_mod", "--out", str(out), "--force")
            self.assertEqual(forced.returncode, 0, forced.stderr)
            self.assertFalse(sentinel.exists())
            self.assertTrue((out / "pack.toml").is_file())

    def test_invalid_slugs_are_rejected(self) -> None:
        invalid = [
            "",
            "UpperCase",
            "has space",
            "has.dot",
            "has/slash",
            "-leading-dash",
            "_leading_underscore",
            "bad$char",
        ]
        with tempfile.TemporaryDirectory(prefix="openbof_invalid_") as tmp:
            for slug in invalid:
                with self.subTest(slug=slug):
                    out = Path(tmp) / "unused"
                    proc_mod = run_scaffold("mod", slug, "--out", str(out))
                    self.assertNotEqual(proc_mod.returncode, 0)
                    self.assertFalse(out.exists())

                    proc_game = run_scaffold("game", slug, "--out", str(out))
                    self.assertNotEqual(proc_game.returncode, 0)
                    self.assertFalse(out.exists())

    def test_game_generates_standalone_game_module_api_project(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_game_test_") as tmp:
            out = Path(tmp) / "star-drift"
            proc = run_scaffold("game", "star-drift", "--out", str(out))
            self.assertEqual(proc.returncode, 0, proc.stderr)

            cmake_text = (out / "CMakeLists.txt").read_text(encoding="utf-8")
            self.assertIn("find_package(OpenBOF CONFIG REQUIRED)", cmake_text)
            self.assertIn("openbof_add_game(", cmake_text)
            self.assertNotIn("entt", cmake_text.lower())

            game_cpp = (out / "src" / "game.cpp").read_text(encoding="utf-8")
            for required in (
                "OPENBOF3_IMPLEMENT_GAME_MODULE",
                "engine_game_module_get_api",
                "engine_validate_services_abi",
                "engine_supports_play",
                "engine_supports_system_registration",
                "engine_supports_frame_hud",
                "draw_2d",
                "submit_hud",
                "serialize_state",
                "deserialize_state",
                "ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE",
            ):
                self.assertIn(required, game_cpp, f"missing {required} in src/game.cpp")
            self.assertIsNone(re.search(r"entt", game_cpp, re.IGNORECASE))
            self.assertIsNone(re.search(r"\bbof3\b", game_cpp, re.IGNORECASE))

            pack_manifest = tomllib.loads(
                (out / "pack" / "pack.toml").read_text(encoding="utf-8")
            )
            self.assertEqual(pack_manifest["pack"]["id"], "star_drift.tc")
            self.assertEqual(pack_manifest["pack"]["type"], "total_conversion")
            self.assertEqual(pack_manifest["pack"]["requires_sdk"], "1.0.0")

            for rel in ("pack/data.luau", "pack/control.luau"):
                text = (out / rel).read_text(encoding="utf-8")
                self.assertTrue(
                    text.startswith("--!strict\n"), f"{rel} missing --!strict"
                )
                self.assertNotRegex(text.lower(), r"\bbof3\b")

            self.assertTrue((out / "README.md").is_file())

    def test_game_refuses_duplicate_and_allows_force_overwrite(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof_game_force_") as tmp:
            out = Path(tmp) / "arena"
            first = run_scaffold("game", "arena", "--out", str(out))
            self.assertEqual(first.returncode, 0, first.stderr)

            second = run_scaffold("game", "arena", "--out", str(out))
            self.assertNotEqual(second.returncode, 0)

            forced = run_scaffold("game", "arena", "--out", str(out), "--force")
            self.assertEqual(forced.returncode, 0, forced.stderr)
            self.assertTrue((out / "src" / "game.cpp").is_file())


if __name__ == "__main__":
    unittest.main()
