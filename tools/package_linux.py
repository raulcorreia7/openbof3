#!/usr/bin/env python3
"""Stage an OpenBOF Linux build without copying player profiles or disc assets."""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import stat
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SANDBOX_PACK_FILES = (
    "pack.toml",
    "data.luau",
    "data-updates.luau",
    "data-final-fixes.luau",
    "control.luau",
)
CAMPAIGN_PACKS = (
    "fast_start",
    "reduced_encounters",
    "escape_rule",
    "wide_stats",
    "menu_labels",
    "quick_menus",
    "quick_menus_plus",
)
TRANSITION_NOTICES = (
    "bof3-decomp-LICENSE.txt",
    "bof3-decomp-NOTICE.txt",
    "bof3-enhanced-LICENSE.txt",
    "bof3-enhanced-NOTICE.txt",
    "psyz-LICENSE.txt",
    "psyz-decomp-LICENSE.txt",
    "psyz-runtime-LICENSE.txt",
    "psyz-platform-LICENSE.txt",
    "minicoro-LICENSE.txt",
    "sha1-NOTICE.txt",
)


def copy_file(source: Path, destination: Path) -> None:
    if source.is_symlink() or not source.is_file():
        raise ValueError(f"expected regular file at {source}")
    destination.parent.mkdir(exist_ok=True, parents=True)
    shutil.copy(source, destination)


def stage_transition_notices(build: Path, stage: Path) -> None:
    source = build / "campaign/notices"
    for name in TRANSITION_NOTICES:
        copy_file(source / name, stage / "notices" / name)


def build_examples(stage: Path) -> None:
    """Build the same external consumer that a player can edit after unpacking."""
    build = stage.parent / "examples"
    subprocess.run(
        [
            "cmake",
            "-S",
            stage / "example",
            "-B",
            build,
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DOpenBOF_DIR={stage / 'share/cmake/OpenBOF'}",
        ],
        check=True,
    )
    subprocess.run(["cmake", "--build", build, "--config", "Release"], check=True)
    for name, output in (
        ("module", "libexternal_game.so"),
        ("module_cpp", "libexternal_game_cpp.so"),
    ):
        module = Path(
            (build / f"{name}-Release.txt").read_text(encoding="utf-8").strip()
        )
        copy_file(module, stage / "lib" / output)


def stage_files(
    build: Path, stage: Path, sandbox: Path, campaign: bool, standalone: bool = False
) -> None:
    # One build tree supplies the module, host and runtime.
    subprocess.run(
        ["cmake", "--install", build, "--component", "GameSDK", "--prefix", stage],
        check=True,
    )
    copy_file(build / "lib/libsandbox_game.so", stage / "lib/libsandbox_game.so")
    if standalone:
        copy_file(build / "bin/openbof", stage / "bin/openbof")
        for library in sorted((build / "lib").glob("libengine*.so*")):
            destination = stage / "lib" / library.name
            if not destination.exists():
                copy_file(library, destination)
    for name in SANDBOX_PACK_FILES:
        copy_file(sandbox / name, stage / "sandbox" / name)
    for name in ("CMakeLists.txt", "game.c", "game.cpp", "pack.toml"):
        copy_file(ROOT / "sdk/tests/external" / name, stage / "example" / name)
    if campaign or standalone:
        build_examples(stage)
    for notice in sorted((ROOT / "docs/notices").glob("*.txt")):
        copy_file(notice, stage / "notices" / notice.name)
    if not campaign:
        return
    for target in ("bin/openbof", "lib/game.so", "lib/game_session.so"):
        copy_file(build / target, stage / target)
    copy_file(
        build / "campaign/libbof3_transition.so", stage / "lib/libbof3_transition.so"
    )
    stage_transition_notices(build, stage)
    copy_file(ROOT / "games/bof3/tools/edition.py", stage / "edition.py")
    for pack in CAMPAIGN_PACKS:
        source = ROOT / "games/bof3/packs" / pack
        dest = stage / "packs" / pack
        copy_file(source / "pack.toml", dest / "pack.toml")
        for name in (
            "data/labels.toml",
            "scripts/data.luau",
            "scripts/data-updates.luau",
            "scripts/data-final-fixes.luau",
        ):
            if (source / name).is_file():
                copy_file(source / name, dest / name)


def relocate(stage: Path) -> list[str]:
    """Rewrite only the staged copies and report required system libraries."""
    external = set()
    for folder, runpath in (("bin", "$ORIGIN/../lib"), ("lib", "$ORIGIN")):
        for path in sorted((stage / folder).iterdir()):
            if path.is_symlink() or not path.is_file():
                raise ValueError(f"unexpected staged entry {path}")
            subprocess.run(["patchelf", "--set-rpath", runpath, path], check=True)
            dependencies = subprocess.check_output(
                ["patchelf", "--print-needed", path], text=True
            )
            for name in dependencies.splitlines():
                if Path(name).name != name:
                    raise ValueError(
                        f"{path.name} requires non-relocatable dependency {name}"
                    )
                if (stage / "lib" / name).is_file():
                    continue
                if name.startswith(
                    ("libengine_", "libbof3_", "libsandbox_", "game_session.")
                ):
                    raise ValueError(f"missing library {name} required by {path.name}")
                external.add(name)
    return sorted(external)


def is_elf(path: Path) -> bool:
    with path.open("rb") as handle:
        return handle.read(4) == b"\x7fELF"


def split_symbols(stage: Path) -> None:
    """Extract DWARF symbols from staged ELF binaries/libraries into stage/symbols/."""
    objcopy = shutil.which("objcopy")
    if not objcopy:
        raise ValueError("objcopy is required for --split-symbols")
    symbols_dir = stage / "symbols"
    symbols_dir.mkdir(parents=True, exist_ok=True)
    entries = []
    for folder in ("bin", "lib"):
        folder_path = stage / folder
        if not folder_path.is_dir():
            continue
        for path in sorted(folder_path.iterdir()):
            if path.is_symlink() or not path.is_file() or not is_elf(path):
                continue
            rel_bin = path.relative_to(stage).as_posix()
            debug_path = symbols_dir / f"{rel_bin}.debug"
            debug_path.parent.mkdir(parents=True, exist_ok=True)
            rel_debug = debug_path.relative_to(stage).as_posix()
            subprocess.run(
                [objcopy, "--only-keep-debug", str(path), str(debug_path)], check=True
            )
            subprocess.run([objcopy, "--strip-debug", str(path)], check=True)
            subprocess.run(
                [objcopy, f"--add-gnu-debuglink={debug_path.name}", str(path)],
                cwd=debug_path.parent,
                check=True,
            )
            with debug_path.open("rb") as source:
                digest = hashlib.file_digest(source, "sha256").hexdigest()
            entries.append(
                {
                    "binary": rel_bin,
                    "debug": rel_debug,
                    "sha256": digest,
                    "size": debug_path.stat().st_size,
                }
            )
    manifest = {"format": 1, "symbols": entries}
    (symbols_dir / "symbols-sha256.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )


def write_metadata(
    stage: Path, campaign: bool, libraries: list[str], standalone: bool = False
) -> None:
    text = """OpenBOF Linux development build

Run these commands from the unpacked directory.
  bin/openbof3_headless --pack sandbox --game ./lib/libsandbox_game.so --ticks 120 --verify-zero-alloc
  cmake -S example -B example-build -DCMAKE_PREFIX_PATH="$PWD"
  cmake --build example-build
  bin/openbof3_headless --pack example --game "$(cat example-build/module.txt)"

Use OpenBOF::GameSDK for C and C++ modules and OpenBOF::Headless for the host.
Third-party notices are in notices/. Payload hashes are in manifest.json.
"""
    if standalone or campaign:
        text += """
Play the included SDK examples without building anything.
  bin/openbof --standalone --game ./lib/libexternal_game.so
  bin/openbof --standalone --game ./lib/libexternal_game_cpp.so

The C example moves a marker with the arrows. Confirm centers it.
The C++ example is a paddle match. Move with Up and Down. First to seven
wins. Confirm restarts the match. F7 reloads the C++ module and restores play.
"""
    if standalone:
        text += """
  bin/openbof --standalone --game ./lib/libsandbox_game.so

The graphical sandbox runs without a disc, campaign provider, or campaign
packs. Collect six beacons with the arrow keys or WASD; Confirm resets the
rover. C and C++ module samples are in example/.
"""
    if campaign:
        text += """
  bin/openbof --standalone --game ./lib/libsandbox_game.so
  bin/openbof --disc "$BOF3_DISC" --profile "$HOME/.local/share/openbof-test"
  bin/openbof --disc "$BOF3_DISC" --mod packs/fast_start --mod packs/reduced_encounters
  python3 edition.py --profile /path/to/packs/catalog.json bin/openbof --disc "$BOF3_DISC"

Omit --profile before the catalog to use the native-resolution texture filter.
With --profile, supply an edition with its own Studio 4x display archive.

Collect six beacons in the sandbox with the arrow keys. Confirm resets the rover.
The campaign requires your own USA CUE and matching BIN files. Keep this
development build private. It still uses the transitional campaign provider.
Enter skips the opening, Z confirms and X cancels. F6 reloads selected packs.
P pauses, Period steps, Left Shift accelerates and F12 saves a PNG in the profile.
"""
    text += "\nSystem library requirements\n" + "\n".join(libraries) + "\n"
    (stage / "README.txt").write_text(text)
    files = []
    for path in sorted(stage.rglob("*")):
        if path.is_dir():
            continue
        with path.open("rb") as source:
            digest = hashlib.file_digest(source, "sha256").hexdigest()
        info = path.stat()
        files.append(
            {
                "path": path.relative_to(stage).as_posix(),
                "sha256": digest,
                "size": info.st_size,
                "mode": f"{stat.S_IMODE(info.st_mode):04o}",
            }
        )
    manifest = {
        "format": 1,
        "campaign_included": campaign,
        "files": files,
        "external_shared_libraries": libraries,
    }
    (stage / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured Linux preset directory")
    parser.add_argument("--jobs", type=int, default=4, help="parallel build jobs")
    parser.add_argument(
        "output", type=Path, help="new directory outside the build tree"
    )
    parser.add_argument("--sandbox-dir", type=Path, default=ROOT / "games/sandbox")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--campaign",
        action="store_true",
        help="include the graphical client and local campaign",
    )
    mode.add_argument(
        "--standalone",
        action="store_true",
        help="include the graphical sandbox client without campaign or disc assets",
    )
    parser.add_argument(
        "--split-symbols",
        action="store_true",
        help="extract ELF debug symbols into symbols/ with .gnu_debuglink and symbols-sha256.json",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    output = args.output.resolve()
    if output.exists():
        parser.error(f"output already exists: {output}")
    if output.is_relative_to(args.build.resolve()) or output.is_relative_to(
        args.sandbox_dir.resolve()
    ):
        parser.error("output must be outside the input directories")
    try:
        # A partial client build can leave an older headless executable using
        # a different C++ GameHost layout. Reconcile all targets before install.
        targets = ["openbof3_headless", "sandbox_game"]
        if args.campaign:
            targets.append("openbof3_campaign")
        elif args.standalone:
            targets.append("openbof3_client")
        subprocess.run(
            [
                "cmake",
                "--build",
                args.build,
                "--parallel",
                str(args.jobs),
                "--target",
                *targets,
            ],
            check=True,
        )
        output.parent.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(dir=output.parent) as temp:
            stage = Path(temp) / "openbof"
            stage_files(
                args.build.resolve(),
                stage,
                args.sandbox_dir,
                args.campaign,
                args.standalone,
            )
            libraries = relocate(stage)
            if args.split_symbols:
                split_symbols(stage)
            write_metadata(stage, args.campaign, libraries, args.standalone)
            stage.rename(output)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
    print(output)


if __name__ == "__main__":
    main()
