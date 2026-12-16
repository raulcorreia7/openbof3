"""List native game units and writable storage in the Linux transition build."""

from __future__ import annotations

import csv
import json
import os
import subprocess
import sys
from pathlib import Path


def storage(
    objdump: str, objects: list[Path]
) -> dict[Path, list[tuple[str, str, int]]]:
    """Include local statics. Exclude read-only tables requiring relocation."""
    result: dict[Path, list[tuple[str, str, int]]] = {}
    for start in range(0, len(objects), 128):
        output = subprocess.check_output(
            [objdump, "-tw", *objects[start : start + 128]],
            env={**os.environ, "LC_ALL": "C"},
            text=True,
        )
        for line in output.splitlines():
            if ":     file format " in line:
                path = Path(line.partition(":     file format ")[0])
                symbols = result[path] = []
                continue
            fields = line.split()
            if len(fields) < 5 or fields[-4] != "O":
                continue
            section, size, name = fields[-3:]
            if section.startswith(
                (".data", ".bss", ".tdata", ".tbss", ".sdata", ".sbss")
            ) and not section.startswith(".data.rel.ro"):
                symbols.append((name, section, int(size, 16)))
    if set(result) != set(objects):
        raise ValueError("objdump did not report every compiled object")
    return result


def inventory(enhanced: Path) -> dict[Path, tuple[str, str]]:
    """Cross-check the build graph against the image manifest, including callback wrappers."""
    native = Path("game/decomp/native").resolve()
    with (native / "sources.tsv").open() as manifest:
        images = {
            unit: image for unit, _, image in csv.reader(manifest, delimiter="\t")
        }
    images["slots.c"] = "runtime"
    paths = {Path(p) for p in (native / "objects.txt").read_text().splitlines()}
    paths.update(Path(p) for p in Path("support.txt").read_text().splitlines())
    units = {}
    game = Path(__file__).resolve().parents[1]
    for entry in json.loads(Path("compile_commands.json").read_text()):
        obj = Path(entry["directory"]) / entry["output"]
        if obj not in paths:
            continue
        source = Path(entry["file"])
        if source.is_relative_to(game / "transition") or source.is_relative_to(
            game / "src"
        ):
            units[obj] = ("support", source.relative_to(game).as_posix())
            continue
        if source == Path("retail_movie.cpp").resolve():
            units[obj] = (
                "support",
                "src/console/cdrom/movie.cpp (retail skip, shared mdec)",
            )
            continue
        if source.is_relative_to(enhanced):
            units[obj] = ("support", source.relative_to(enhanced).as_posix())
            continue
        wrapper = source.relative_to(native)
        if wrapper.name in ("port_boot_callbacks.c", "port_xa_callbacks.c"):
            included = source.read_text().splitlines()[0].split('"')[1]
            wrapper = wrapper.with_name(included)
        unit = wrapper.as_posix()
        units[obj] = (images.pop(unit), unit)
    retired = set(Path("retired.txt").read_text().splitlines())
    wrappers = set(Path("header-wrappers.txt").read_text().split())
    if not wrappers.isdisjoint(retired) or any(
        not unit.endswith("/data.c") for unit in wrappers
    ):
        raise ValueError("header-only wrappers must be separate from retired behavior")
    omitted = retired | wrappers
    if images.keys() != omitted:
        raise ValueError(
            f"unexpected missing units {sorted(images.keys() - omitted)}, "
            f"unexpectedly compiled units {sorted(omitted - images.keys())}"
        )
    if set(units) != paths:
        raise ValueError("compiled objects do not match the native source manifest")
    return units


def main(objdump: str, revision: str, enhanced_dir: str) -> None:
    enhanced = Path(enhanced_dir)
    units = inventory(enhanced)
    symbols = storage(objdump, list(units))
    with Path("retirement.tsv").open("w", newline="") as output:
        table = csv.writer(output, delimiter="\t", lineterminator="\n")
        table.writerow(
            [
                "decomp",
                "enhanced",
                "image",
                "unit",
                "status",
                "symbol",
                "section",
                "bytes",
            ]
        )
        for obj, (image, unit) in sorted(units.items(), key=lambda row: row[1]):
            prefix = [
                revision,
                enhanced.name.removeprefix("enhanced-"),
                image,
                unit,
                "compiled",
            ]
            table.writerow([*prefix, "", "", ""])
            for symbol in sorted(symbols[obj]):
                table.writerow([*prefix, *symbol])
    print(
        f"{len(units)} compiled units, {sum(map(len, symbols.values()))} writable symbols"
    )


if __name__ == "__main__":
    main(*sys.argv[1:])
