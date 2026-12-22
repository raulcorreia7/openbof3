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
SDK_BUILD = ROOT / "build/linux-sdk"
CAMPAIGN_BUILD = ROOT / "build/linux-game"
SANDBOX_BUILD = ROOT / "build/linux-sandbox"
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


def _patchelf() -> str:
    return shutil.which("patchelf") or str(Path.home() / ".local/bin/patchelf")


class PackageLinuxTest(unittest.TestCase):
    def test_relocated_bundle_runs_offline(self) -> None:
        if (
            not (CAMPAIGN_BUILD / "bin/openbof3_headless").is_file()
            or not (CAMPAIGN_BUILD / "lib/libsandbox_game.so").is_file()
        ):
            self.skipTest("build the campaign and sandbox with make bundle first")
        patchelf = _patchelf()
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
            for notice in packager.TRANSITION_NOTICES:
                self.assertTrue((output / "notices" / notice).is_file(), notice)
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

    def test_standalone_bundle_runs_offline(self) -> None:
        required = (
            "bin/openbof3_headless",
            "bin/openbof",
            "lib/libsandbox_game.so",
            "lib/libengine_core.so",
            "lib/libengine_sim.so",
        )
        if not all((SANDBOX_BUILD / name).is_file() for name in required):
            self.skipTest("build the standalone sandbox preset first")
        patchelf = _patchelf()
        if not Path(patchelf).is_file():
            self.skipTest("patchelf is missing")
        with tempfile.TemporaryDirectory(prefix="openbof-standalone-test-") as temp:
            temp_path = Path(temp)
            sandbox = temp_path / "sandbox-input"
            sandbox.mkdir()
            for name in packager.SANDBOX_PACK_FILES:
                shutil.copy2(SANDBOX / name, sandbox / name)
            strays = ("save.sav", "art.png", "leak.cpp", "disc.cue", "track1.bin")
            for stray in strays:
                (sandbox / stray).write_text("not allowed", encoding="utf-8")
            output = temp_path / "bundle"
            cmd = [
                sys.executable,
                "-B",
                str(ROOT / "tools/package_linux.py"),
                str(SANDBOX_BUILD),
                str(output),
                "--sandbox-dir",
                str(sandbox),
                "--standalone",
            ]
            proc = subprocess.run(cmd, text=True, capture_output=True, check=False)
            self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)

            manifest = json.loads(
                (output / "manifest.json").read_text(encoding="utf-8")
            )
            self.assertFalse(manifest["campaign_included"])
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
                "bin/openbof3_headless",
                "bin/openbof",
                "lib/libsandbox_game.so",
                "lib/libexternal_game.so",
                "lib/libexternal_game_cpp.so",
                "example/CMakeLists.txt",
                "example/game.c",
                "example/game.cpp",
                "example/pack.toml",
                "include/openbof/sdk/game_api.h",
                "include/engine/sim/game_api_abi.h",
                "share/cmake/OpenBOF/OpenBOFConfig.cmake",
            ):
                self.assertTrue((output / name).is_file(), name)
            for library in (SANDBOX_BUILD / "lib").glob("libengine*.so*"):
                self.assertTrue((output / "lib" / library.name).is_file(), library.name)
            for notice in (ROOT / "docs/notices").glob("*.txt"):
                self.assertTrue(
                    (output / "notices" / notice.name).is_file(), notice.name
                )
            for name in packager.SANDBOX_PACK_FILES:
                self.assertTrue((output / "sandbox" / name).is_file(), name)
            for stray in strays:
                self.assertFalse(list(output.rglob(stray)), stray)

            for name in (
                "lib/game.so",
                "lib/game_session.so",
                "lib/game_legacy.so",
                "lib/libbof3_transition.so",
                "lib/libbof3_game.so",
                "edition.py",
                "packs",
            ):
                self.assertFalse((output / name).exists(), name)
            self.assertFalse(
                any(output.glob("lib/libbof3_*")), "campaign library staged"
            )
            self.assertFalse(any(output.glob("lib/game*.so")), "game library staged")
            readme = (output / "README.txt").read_text(encoding="utf-8")
            self.assertIn(
                "bin/openbof --standalone --game ./lib/libsandbox_game.so", readme
            )
            self.assertNotIn("bin/openbof --disc", readme)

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

            for binary, needed in (("bin/openbof", "libengine_sim.so"),):
                ldd = subprocess.run(
                    ["/usr/bin/ldd", str(relocated / binary)],
                    cwd=relocated,
                    env=env,
                    text=True,
                    capture_output=True,
                    check=False,
                )
                self.assertEqual(ldd.returncode, 0, ldd.stderr)
                self.assertNotIn("not found", ldd.stdout)
                resolved = {
                    Path(line.split(" => ", 1)[1].rsplit(" (", 1)[0]).resolve()
                    for line in ldd.stdout.splitlines()
                    if line.strip().startswith(needed + " => ")
                }
                self.assertEqual(resolved, {(relocated / "lib" / needed).resolve()})
                self.assertNotIn(str(SDK_BUILD), ldd.stdout)
                self.assertNotIn(str(CAMPAIGN_BUILD), ldd.stdout)
                self.assertNotIn(str(SANDBOX_BUILD), ldd.stdout)

    def test_transition_notices_include_only_generated_notices(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof-package-notices-") as temp:
            root = Path(temp)
            build = root / "build"
            source = build / "campaign/notices"
            source.mkdir(parents=True)
            for name in packager.TRANSITION_NOTICES:
                (source / name).write_text(name + "\n", encoding="utf-8")
            for stray in ("disc.cue", "track1.bin", "leak.cpp"):
                (source / stray).write_text("not allowed\n", encoding="utf-8")
            (build / "campaign/decomp-pin/src").mkdir(parents=True)
            (build / "campaign/decomp-pin/src/retail.c").write_text(
                "not allowed\n", encoding="utf-8"
            )
            stage = root / "stage"
            packager.stage_transition_notices(build, stage)
            copied = sorted(path.name for path in (stage / "notices").iterdir())
            self.assertEqual(copied, sorted(packager.TRANSITION_NOTICES))
            self.assertFalse(any(stage.rglob("*.cue")))
            self.assertFalse(any(stage.rglob("*.bin")))
            self.assertFalse(any(stage.rglob("*.c")))
            self.assertFalse(any(stage.rglob("*.cpp")))

            (source / packager.TRANSITION_NOTICES[-1]).unlink()
            with self.assertRaisesRegex(ValueError, "expected regular file"):
                packager.stage_transition_notices(build, root / "missing-stage")

            shutil.rmtree(source)
            with self.assertRaisesRegex(ValueError, "expected regular file"):
                packager.stage_transition_notices(build, root / "no-notices-stage")

    def test_campaign_and_standalone_are_mutually_exclusive(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openbof-package-mode-") as temp:
            output = Path(temp) / "bundle"
            proc = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(ROOT / "tools/package_linux.py"),
                    str(CAMPAIGN_BUILD),
                    str(output),
                    "--campaign",
                    "--standalone",
                ],
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn("not allowed with argument", proc.stderr)
            self.assertFalse(output.exists())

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
            # Non-ELF file must be ignored cleanly.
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
