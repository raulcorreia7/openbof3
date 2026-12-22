#!/usr/bin/env python3
"""Tests for tools/migrate_pack.py."""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/migrate_pack.py"


def _run(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-B", str(SCRIPT), *args],
        text=True,
        capture_output=True,
        check=False,
    )


def _create_v1_pack(pack_dir: Path, *, with_cook: bool = True) -> None:
    pack_dir.mkdir(parents=True, exist_ok=True)
    (pack_dir / "pack.toml").write_text(
        """# sample pack comment
[pack]
id = "demo.sample"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
base_game = "1.0.0"
""",
        encoding="utf-8",
    )
    (pack_dir / "data").mkdir()
    (pack_dir / "data/items.toml").write_text(
        '[[item]]\nid = "herb"\nprice = 10\n', encoding="utf-8"
    )
    (pack_dir / "scripts").mkdir()
    (pack_dir / "scripts/data.luau").write_text("return {}\n", encoding="utf-8")
    # Excluded files must not affect content_digest.
    (pack_dir / ".git").mkdir()
    (pack_dir / ".git/HEAD").write_text("ref: refs/heads/main\n", encoding="utf-8")
    (pack_dir / "old.bak").write_text("ignored\n", encoding="utf-8")

    if with_cook:
        item_sha = hashlib.sha256(
            (pack_dir / "data/items.toml").read_bytes()
        ).hexdigest()
        cook = {
            "format_version": 1,
            "cooker": "test",
            "entries": [{"path": "data/items.toml", "sha256": item_sha}],
        }
        (pack_dir / "cook_manifest.json").write_text(
            json.dumps(cook, indent=2) + "\n", encoding="utf-8"
        )


class MigratePackTest(unittest.TestCase):
    def test_dry_run_does_not_mutate_and_matches_migrated_digest(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof-migrate-dry-") as temp:
            pack_dir = Path(temp) / "pack"
            _create_v1_pack(pack_dir)
            orig_toml = (pack_dir / "pack.toml").read_text(encoding="utf-8")
            orig_cook = (pack_dir / "cook_manifest.json").read_text(encoding="utf-8")

            dry = _run(
                "--pack-dir",
                str(pack_dir),
                "--dry-run",
                "--capabilities",
                "audio.dsp,ui_theme-v2",
            )
            self.assertEqual(dry.returncode, 0, dry.stderr)
            self.assertIn("pack.toml would_change=True", dry.stdout)
            self.assertIn("cook_manifest.json would_change=True", dry.stdout)
            self.assertEqual(
                (pack_dir / "pack.toml").read_text(encoding="utf-8"), orig_toml
            )
            self.assertEqual(
                (pack_dir / "cook_manifest.json").read_text(encoding="utf-8"), orig_cook
            )
            self.assertFalse((pack_dir / "pack.toml.bak").exists())
            self.assertFalse((pack_dir / "cook_manifest.json.bak").exists())

            # Validate must fail before migration and must not mutate files.
            pre_val = _run("--pack-dir", str(pack_dir), "--validate")
            self.assertNotEqual(pre_val.returncode, 0)
            self.assertFalse((pack_dir / "pack.toml.bak").exists())

            # Migrate for real.
            mig = _run(
                "--pack-dir",
                str(pack_dir),
                "--capabilities",
                "audio.dsp,ui_theme-v2",
            )
            self.assertEqual(mig.returncode, 0, mig.stderr)
            self.assertEqual(
                (pack_dir / "pack.toml.bak").read_text(encoding="utf-8"), orig_toml
            )
            self.assertEqual(
                (pack_dir / "cook_manifest.json.bak").read_text(encoding="utf-8"),
                orig_cook,
            )

            migrated_toml = tomllib.loads(
                (pack_dir / "pack.toml").read_text(encoding="utf-8")
            )
            self.assertEqual(migrated_toml["pack"]["format_version"], 2)
            self.assertEqual(
                migrated_toml["pack"]["capabilities"], ["audio.dsp", "ui_theme-v2"]
            )
            self.assertEqual(migrated_toml["dependencies"]["base_game"], "1.0.0")
            self.assertTrue(
                migrated_toml["pack"]["content_digest"].startswith("sha256:")
            )
            self.assertIn(migrated_toml["pack"]["content_digest"], dry.stdout)

            migrated_cook = json.loads(
                (pack_dir / "cook_manifest.json").read_text(encoding="utf-8")
            )
            self.assertEqual(migrated_cook["format_version"], 2)

            # Post-migration validate passes.
            post_val = _run("--pack-dir", str(pack_dir), "--validate")
            self.assertEqual(post_val.returncode, 0, post_val.stderr)

            # Modifying an excluded file (.bak or .git) does not break digest validation.
            (pack_dir / ".git/HEAD").write_text("changed\n", encoding="utf-8")
            (pack_dir / "extra.bak").write_text("changed\n", encoding="utf-8")
            self.assertEqual(
                _run("--pack-dir", str(pack_dir), "--validate").returncode, 0
            )

            # Modifying a real asset breaks digest validation.
            (pack_dir / "scripts/data.luau").write_text(
                "return {x=1}\n", encoding="utf-8"
            )
            bad_val = _run("--pack-dir", str(pack_dir), "--validate")
            self.assertNotEqual(bad_val.returncode, 0)
            self.assertIn("content_digest mismatch", bad_val.stderr)

    def test_root_level_pack_and_invalid_capabilities(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof-migrate-root-") as temp:
            pack_dir = Path(temp) / "root_pack"
            pack_dir.mkdir()
            (pack_dir / "pack.toml").write_text(
                'id = "root.pack"\nversion = "0.1.0"\nrequires_sdk = "1.0.0"\ntype = "mod"\n',
                encoding="utf-8",
            )
            (pack_dir / "content.txt").write_text("hello\n", encoding="utf-8")

            bad_cap = _run("--pack-dir", str(pack_dir), "--capabilities", "BadCap")
            self.assertNotEqual(bad_cap.returncode, 0)
            self.assertIn("invalid capability", bad_cap.stderr)

            dup_cap = _run("--pack-dir", str(pack_dir), "--capabilities", "a,a")
            self.assertNotEqual(dup_cap.returncode, 0)
            self.assertIn("duplicate capability", dup_cap.stderr)

            ok = _run("--pack-dir", str(pack_dir))
            self.assertEqual(ok.returncode, 0, ok.stderr)
            self.assertEqual(
                _run("--pack-dir", str(pack_dir), "--validate").returncode, 0
            )

    def test_rejects_invalid_v2_cook_manifest_entry_digest(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof-migrate-badcook-") as temp:
            pack_dir = Path(temp) / "pack"
            _create_v1_pack(pack_dir, with_cook=False)
            (pack_dir / "cook_manifest.json").write_text(
                json.dumps({"format_version": 1, "entries": [{"sha256": "not-hex"}]}),
                encoding="utf-8",
            )
            res = _run("--pack-dir", str(pack_dir))
            self.assertNotEqual(res.returncode, 0)
            self.assertIn("invalid sha256", res.stderr)
            self.assertFalse((pack_dir / "pack.toml.bak").exists())


if __name__ == "__main__":
    unittest.main()
