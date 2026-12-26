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
CAMPAIGN_PACKS = (
    "fast_start",
    "reduced_encounters",
    "escape_rule",
    "wide_stats",
    "menu_labels",
    "quick_menus",
    "quick_menus_plus",
)


def copy_file(source: Path, destination: Path) -> None:
    if source.is_symlink() or not source.is_file():
        raise ValueError(f"expected regular file at {source}")
    destination.parent.mkdir(exist_ok=True, parents=True)
    shutil.copy(source, destination)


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
            f"-DEngineSDK_DIR={stage / 'share/cmake/EngineSDK'}",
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


def stage_files(build: Path, stage: Path, include_game: bool) -> None:
    # One build tree supplies the module, host and runtime.
    subprocess.run(
        ["cmake", "--install", build, "--component", "GameSDK", "--prefix", stage],
        check=True,
    )
    for name in ("CMakeLists.txt", "game.c", "game.cpp", "pack.toml"):
        copy_file(ROOT / "sdk/tests/external" / name, stage / "example" / name)
    if include_game:
        build_examples(stage)
    for notice in sorted((ROOT / "docs/notices").glob("*.txt")):
        copy_file(notice, stage / "notices" / notice.name)
    if not include_game:
        return
    for target in ("bin/openbof", "lib/game.so", "lib/bof3_importer.so"):
        copy_file(build / target, stage / target)
    provider_lib = build / "lib/bof3_disc_provider.so"
    if provider_lib.is_file():
        copy_file(provider_lib, stage / "lib/bof3_disc_provider.so")
    for library in sorted((build / "lib").glob("libengine*.so*")):
        destination = stage / "lib" / library.name
        if not destination.exists():
            copy_file(library, destination)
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
                if name.startswith(("libengine_", "libbof3_", "bof3_importer.")):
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


def write_metadata(stage: Path, include_game: bool, libraries: list[str]) -> None:
    text = """OpenBOF Linux development build

Run these commands from the unpacked directory.
  cmake -S example -B example-build -DCMAKE_PREFIX_PATH="$PWD"
  cmake --build example-build
  bin/host_headless --pack example --game "$(cat example-build/module.txt)"

Use Engine::GameSDK for C and C++ modules and Engine::Headless for the host.
Third-party notices are in notices/. Payload hashes are in manifest.json.
"""
    if include_game:
        text += """
Play the included SDK examples without building anything.
  bin/openbof --standalone --game ./lib/libexternal_game.so
  bin/openbof --standalone --game ./lib/libexternal_game_cpp.so

The C example moves a marker with the arrows. Confirm centers it.
The C++ example is a paddle match. Move with Up and Down. First to seven
wins. Confirm restarts the match. F7 reloads the C++ module and restores play.

  bin/openbof --disc "$BOF3_DISC" --profile "$HOME/.local/share/openbof-test"
  bin/openbof --disc "$BOF3_DISC" --mod packs/fast_start --mod packs/reduced_encounters
  python3 edition.py --profile /path/to/packs/catalog.json bin/openbof --disc "$BOF3_DISC"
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
        "game_included": include_game,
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
    parser.add_argument(
        "--game",
        action="store_true",
        help="include the graphical client, native game module, and retail importer",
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
    if output.is_relative_to(args.build.resolve()):
        parser.error("output must be outside the input directories")
    try:
        targets = ["host_headless"]
        if args.game:
            targets.extend(["host_desktop", "bof3_game", "bof3_importer"])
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
            stage_files(args.build.resolve(), stage, args.game)
            libraries = relocate(stage)
            if args.split_symbols:
                split_symbols(stage)
            write_metadata(stage, args.game, libraries)
            stage.rename(output)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
    print(output)


if __name__ == "__main__":
    main()
