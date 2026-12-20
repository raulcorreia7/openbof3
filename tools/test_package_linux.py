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

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package_linux as packager

ROOT = Path(__file__).resolve().parent.parent
SDK_BUILD = ROOT / "build/linux-sdk"
CAMPAIGN_BUILD = ROOT / "build/linux-game"
SANDBOX = ROOT / "games/sandbox"


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _is_elf(path: Path) -> bool:
    with path.open("rb") as handle:
        return handle.read(4) == b"\x7fELF"


class PackageLinuxTest(unittest.TestCase):
    def test_relocated_bundle_runs_offline(self) -> None:
        if (
            not (CAMPAIGN_BUILD / "bin/openbof3_headless").is_file()
            or not (CAMPAIGN_BUILD / "lib/libsandbox_game.so").is_file()
        ):
            self.skipTest("build the campaign and sandbox with make bundle first")
        patchelf = shutil.which("patchelf") or str(Path.home() / ".local/bin/patchelf")
        if not Path(patchelf).is_file():
            self.skipTest("patchelf is missing")
        with tempfile.TemporaryDirectory(prefix="openbof-package-test-") as temp:
            temp_path = Path(temp)
            sandbox = temp_path / "sandbox-input"
            sandbox.mkdir()
            for name in packager.SANDBOX_PACK_FILES:
                shutil.copy2(SANDBOX / name, sandbox / name)
            for stray in ("save.sav", "art.png", "leak.cpp", "disc.cue"):
                (sandbox / stray).write_text("not allowed", encoding="utf-8")
            output = temp_path / "bundle"
            cmd = [
                sys.executable,
                "-B",
                str(ROOT / "tools/package_linux.py"),
                str(CAMPAIGN_BUILD),
                str(output),
                "--sandbox-dir",
                str(sandbox),
                "--campaign",
            ]
            proc = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)

            manifest = json.loads(
                (output / "manifest.json").read_text(encoding="utf-8")
            )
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

            self.assertTrue((output / "bin/openbof3_headless").is_file())
            self.assertTrue((output / "lib/libsandbox_game.so").is_file())
            for name in ("game.so", "game_session.so", "libbof3_transition.so"):
                self.assertTrue((output / "lib" / name).is_file(), name)
            self.assertTrue((output / "bin/openbof").is_file())
            for name in packager.SANDBOX_PACK_FILES:
                self.assertTrue((output / "sandbox" / name).is_file(), name)
            for stray in ("save.sav", "art.png", "leak.cpp", "disc.cue"):
                self.assertFalse((output / "sandbox" / stray).exists(), stray)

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

            relocated = temp_path / "relocated"
            shutil.copytree(output, relocated)
            home = temp_path / "home"
            home.mkdir()
            env = {
                "PATH": "/usr/bin:/bin",
                "HOME": str(home),
                "XDG_DATA_HOME": str(temp_path / "xdg-data"),
                "XDG_CONFIG_HOME": str(temp_path / "xdg-config"),
                "SDL_AUDIO_DRIVER": "dummy",
                "SDL_AUDIODRIVER": "dummy",
                "SDL_VIDEODRIVER": "dummy",
                "PULSE_SERVER": "/dev/null",
                "PIPEWIRE_REMOTE": "/dev/null",
                "LANG": "C",
            }
            run = subprocess.run(
                [
                    str(relocated / "bin/openbof3_headless"),
                    "--pack",
                    str(relocated / "sandbox"),
                    "--game",
                    str(relocated / "lib/libsandbox_game.so"),
                    "--ticks",
                    "120",
                    "--verify-zero-alloc",
                    "--verify-formats",
                ],
                cwd=relocated,
                env=env,
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(run.returncode, 0, run.stderr + run.stdout)
            self.assertIn("pack_id=sandbox.tc", run.stdout)
            self.assertIn("steady_state_allocs=0", run.stdout)

            version = subprocess.run(
                [str(relocated / "bin/openbof"), "--version"],
                cwd=relocated,
                env=env,
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(version.returncode, 0, version.stderr)
            self.assertIn("OpenBOF", version.stdout)

            ldd = subprocess.run(
                ["/usr/bin/ldd", str(relocated / "lib/game_session.so")],
                cwd=relocated,
                env=env,
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertEqual(ldd.returncode, 0, ldd.stderr)
            self.assertNotIn("not found", ldd.stdout)
            self.assertIn(str(relocated / "lib/libbof3_transition.so"), ldd.stdout)
            self.assertIn(str(relocated / "lib/libengine_sim.so"), ldd.stdout)
            self.assertNotIn(str(SDK_BUILD), ldd.stdout)
            self.assertNotIn(str(CAMPAIGN_BUILD), ldd.stdout)

            again = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertNotEqual(again.returncode, 0)
            self.assertIn("already exists", again.stderr)


if __name__ == "__main__":
    unittest.main()
