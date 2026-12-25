"""Focused tests for the texture edition catalog launcher."""

import hashlib
import io
import json
import sys
import tempfile
import unittest
import zipfile
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import edition

KEY = "128x32-3fd66f1f2c5fb219"


class EditionTest(unittest.TestCase):
    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.addCleanup(self.tempdir.cleanup)
        self.root = Path(self.tempdir.name)

    def add_pack(self, name, manifest, textures, files=()):
        path = self.root / name
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("mod.toml", manifest)
            for member, content in files:
                archive.writestr(member, content)
        data = path.read_bytes()
        entry = {
            "file": name,
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "textures": textures,
        }
        return path, entry

    def add_texture(self, name="edition-textures.pk4", key=KEY):
        manifest = f'api_version = 1\nid = "{Path(name).stem}"\ntextures = true\n'
        return self.add_pack(
            name, manifest, [key], [(f"media/render/{key}.png", b"png")]
        )

    def add_profile(self, name="edition-profile.pk4", lighting=False):
        manifest = (
            f'api_version = 1\nid = "{Path(name).stem}"\nprofile = "profile.toml"\n'
        )
        content = "schema_version = 2\n[display.resolution]\ninternal_res = 4\n"
        if lighting:
            content += '[display.atmosphere]\nradiance_cascades="low"\n'
        return self.add_pack(name, manifest, [], [("profile.toml", content)])

    def write_catalog(self, entries):
        catalog = self.root / "catalog.json"
        catalog.write_text(json.dumps({"version": 1, "scale": 4, "packs": entries}))
        return catalog

    def launch(self, argv):
        output = io.StringIO()
        with (
            patch.object(sys, "argv", ["edition.py", *argv]),
            patch.object(edition.os, "execvp") as execvp,
            redirect_stdout(output),
        ):
            edition.main()
        return execvp

    def test_profile_skipped_without_flag(self):
        texture, texture_entry = self.add_texture()
        _, profile_entry = self.add_profile()
        catalog = self.write_catalog([texture_entry, profile_entry])
        self.assertEqual(edition.texture_packs(catalog), [texture])
        execvp = self.launch([str(catalog), "openbof", "--disc", "disc"])
        execvp.assert_called_once_with(
            "openbof", ["openbof", "--mod", str(texture), "--disc", "disc"]
        )

    def test_profile_included_with_flag(self):
        texture, texture_entry = self.add_texture()
        profile, profile_entry = self.add_profile()
        catalog = self.write_catalog([texture_entry, profile_entry])
        execvp = self.launch(["--profile", str(catalog), "openbof", "--disc", "disc"])
        execvp.assert_called_once_with(
            "openbof",
            [
                "openbof",
                "--mod",
                str(texture),
                "--mod",
                str(profile),
                "--disc",
                "disc",
            ],
        )

    def test_missing_profile_errors_with_flag(self):
        _, texture_entry = self.add_texture()
        catalog = self.write_catalog([texture_entry])
        with (
            patch.object(
                sys, "argv", ["edition.py", "--profile", str(catalog), "openbof"]
            ),
            patch.object(edition.os, "execvp") as execvp,
            patch.object(sys, "stderr", new_callable=io.StringIO) as stderr,
            redirect_stdout(io.StringIO()),
            self.assertRaises(SystemExit) as raised,
        ):
            edition.main()
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("catalog has no display profile", stderr.getvalue())
        execvp.assert_not_called()

    def test_multiple_profiles_rejected(self):
        _, texture_entry = self.add_texture()
        _, first = self.add_profile("first-profile.pk4")
        _, second = self.add_profile("second-profile.pk4")
        catalog = self.write_catalog([texture_entry, first, second])
        with self.assertRaisesRegex(ValueError, "at most one display profile"):
            edition.texture_packs(catalog)

    def test_selects_only_base_profile_from_edition_catalog(self):
        texture, pack = self.add_texture()
        base, plain = self.add_profile("edition-4x.pk4")
        _, balanced = self.add_profile("edition-balanced.pk4", lighting=True)
        _, radiant = self.add_profile("other-lighting.pk4", lighting=True)
        catalog = self.write_catalog([balanced, pack, plain, radiant])
        run = self.launch(["--profile", str(catalog), "openbof"])
        run.assert_called_once_with(
            "openbof", ["openbof", "--mod", str(texture), "--mod", str(base)]
        )

    def test_profile_archive_validation(self):
        _, texture_entry = self.add_texture()
        _, profile_entry = self.add_profile()
        for label, patch_entry, error in [
            ("size", {"bytes": 0}, "size differs"),
            ("checksum", {"sha256": "0" * 64}, "checksum differs"),
        ]:
            with self.subTest(label=label):
                entry = {**profile_entry, **patch_entry}
                catalog = self.write_catalog([texture_entry, entry])
                with self.assertRaisesRegex(ValueError, error):
                    edition.texture_packs(catalog)

        cases = [
            ("version", 'api_version = 2\nid = "{stem}"\nprofile = "profile.toml"\n'),
            ("id", 'api_version = 1\nid = "wrong"\nprofile = "profile.toml"\n'),
            (
                "profile",
                'api_version = 1\nid = "{stem}"\nprofile = "other.toml"\n',
            ),
            (
                "textures",
                (
                    'api_version = 1\nid = "{stem}"\nprofile = "profile.toml"\n'
                    "textures = true\n"
                ),
            ),
        ]
        for index, (label, template) in enumerate(cases):
            name = f"bad-profile-{index}.pk4"
            _, entry = self.add_pack(
                name,
                template.format(stem=Path(name).stem),
                [],
                [("profile.toml", "schema_version = 2\n")],
            )
            with self.subTest(label=label):
                catalog = self.write_catalog([texture_entry, entry])
                with self.assertRaisesRegex(ValueError, "not a v1 display profile"):
                    edition.texture_packs(catalog)

        name = "missing-profile-file.pk4"
        _, entry = self.add_pack(
            name,
            f'api_version = 1\nid = "{Path(name).stem}"\nprofile = "profile.toml"\n',
            [],
        )
        catalog = self.write_catalog([texture_entry, entry])
        with self.assertRaisesRegex(ValueError, "not a v1 display profile"):
            edition.texture_packs(catalog)

    def test_non_list_textures_rejected(self):
        _, texture_entry = self.add_texture()
        catalog = self.write_catalog([{**texture_entry, "textures": "not-a-list"}])
        with self.assertRaisesRegex(TypeError, "texture keys must be a list"):
            edition.texture_packs(catalog)

    def test_invalid_texture_filenames_rejected(self):
        for index, key in enumerate(
            [
                "128x32-3FD66F1F2C5FB219",
                "0128x32-3fd66f1f2c5fb219",
                "128x32-3fd66f1f2c5fb21",
                "0x32-3fd66f1f2c5fb219",
            ]
        ):
            name = f"bad-texture-{index}.pk4"
            manifest = f'api_version = 1\nid = "{Path(name).stem}"\ntextures = true\n'
            _, entry = self.add_pack(
                name, manifest, [key], [(f"media/render/{key}.png", b"png")]
            )
            with self.subTest(key=key):
                catalog = self.write_catalog([entry])
                with self.assertRaisesRegex(
                    ValueError, "non-canonical texture filenames"
                ):
                    edition.texture_packs(catalog)

    def test_catalog_parsed_once(self):
        _, texture_entry = self.add_texture()
        _, profile_entry = self.add_profile()
        catalog = self.write_catalog([texture_entry, profile_entry])
        with (
            patch.object(sys, "argv", ["edition.py", "--profile", str(catalog)]),
            patch.object(edition.json, "loads", wraps=json.loads) as loads,
            redirect_stdout(io.StringIO()),
        ):
            edition.main()
        self.assertEqual(loads.call_count, 1)


if __name__ == "__main__":
    unittest.main()
