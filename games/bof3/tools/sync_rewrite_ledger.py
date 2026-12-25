#!/usr/bin/env python3
"""Traceability & rewrite-ledger sync tool for games/bof3/.

Supports:
  --find <query> : Search docs/rewrite_leaves.json, source_index/ports.py, and
                   `Source:` anchors across games/bof3/.
  --write        : Populate verified `source_file` mappings for all 974 leaves in
                   docs/rewrite_leaves.json and validate them.
  --check        : Verify all 974/974 leaves have existing `source_file` paths
                   under games/bof3/ and that `Source:` anchors exist on disk.
"""

from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

TOOLS_DIR = Path(__file__).resolve().parent
BOF3_DIR = TOOLS_DIR.parent
ROOT = BOF3_DIR.parent.parent
JSON_PATH = ROOT / "docs" / "rewrite_leaves.json"

sys.path.insert(0, str(TOOLS_DIR))
from source_index.ports import PORTS  # noqa: E402

SOURCE_ANCHOR_RE = re.compile(r"Source:\s*(.+)$")
AREA_NUM_RE = re.compile(r"area(\d{3})", re.IGNORECASE)
SCENA_NUM_RE = re.compile(r"scena(\d{2})", re.IGNORECASE)
BOSS_NUM_RE = re.compile(r"boss(\d{3})", re.IGNORECASE)
MAGIC_NUM_RE = re.compile(r"magic(\d{3})", re.IGNORECASE)

FAMILY_SOURCE_MAP: dict[str, str] = {
    "RW-01": "games/bof3/render/scene/scene_host.cpp",
    "RW-02": "games/bof3/render/ui/title_overlay.cpp",
    "RW-03": "games/bof3/systems/core/frame_dispatch.hpp",
    "RW-04": "games/bof3/systems/core/scenario_conditions.hpp",
    "RW-05": "games/bof3/systems/core/play_clock.hpp",
    "RW-06": "games/bof3/systems/core/scenario_state.hpp",
    "RW-07": "games/bof3/assets/import/disc_mount.cpp",
    "RW-08": "games/bof3/assets/schema/terrain.hpp",
    "RW-09": "games/bof3/assets/import/field_actors.cpp",
    "RW-10": "games/bof3/systems/script/actor_script_vm.cpp",
    "RW-11": "games/bof3/story/data/area_shared.cpp",
    "RW-12": "games/bof3/systems/field/field_collision.cpp",
    "RW-13": "games/bof3/systems/party/leader_switch.hpp",
    "RW-14": "games/bof3/systems/field/field_party_actions.cpp",
    "RW-15": "games/bof3/systems/field/field_camera.cpp",
    "RW-16": "games/bof3/systems/battle/encounter_pacing.hpp",
    "RW-17": "games/bof3/systems/field/field_actor.hpp",
    "RW-18": "games/bof3/systems/field/actor_motion.hpp",
    "RW-19": "games/bof3/systems/field/block_motion.hpp",
    "RW-20": "games/bof3/systems/script/actor_script_ops.cpp",
    "RW-21": "games/bof3/story/data/scenario_program.hpp",
    "RW-22": "games/bof3/systems/field/dialogue_box.cpp",
    "RW-23": "games/bof3/systems/field/dialogue_choices.hpp",
    "RW-24": "games/bof3/render/ui/bitmap_font.cpp",
    "RW-25": "games/bof3/systems/party/systems_party.cpp",
    "RW-26": "games/bof3/systems/party/progression.cpp",
    "RW-27": "games/bof3/systems/party/equipment.cpp",
    "RW-28": "games/bof3/systems/battle/ability_rules.hpp",
    "RW-29": "games/bof3/systems/party/masters.cpp",
    "RW-30": "games/bof3/systems/field/shop_controller.cpp",
    "RW-31": "games/bof3/systems/party/dragon.cpp",
    "RW-32": "games/bof3/systems/field/menu_overlay_helpers.cpp",
    "RW-33": "games/bof3/systems/field/inn_controller.cpp",
    "RW-34": "games/bof3/systems/field/camp_menu.cpp",
    "RW-35": "games/bof3/systems/save/memory_card.cpp",
    "RW-36": "games/bof3/systems/battle/combat_resolver.cpp",
    "RW-37": "games/bof3/systems/battle/turn_scheduler.cpp",
    "RW-38": "games/bof3/systems/battle/command_ring.cpp",
    "RW-39": "games/bof3/systems/battle/battle_damage.hpp",
    "RW-40": "games/bof3/systems/battle/combat_formulas.hpp",
    "RW-41": "games/bof3/story/data/boss_registry.cpp",
    "RW-42": "games/bof3/story/data/bmagic_registry.cpp",
    "RW-43": "games/bof3/story/data/batl_overlays.cpp",
    "RW-44": "games/bof3/systems/world/world_map_controller.cpp",
    "RW-45": "games/bof3/systems/field/fishing_controller.cpp",
    "RW-46": "games/bof3/systems/field/fairy_village_controller.cpp",
    "RW-47": "games/bof3/story/adult/parch_shisu.hpp",
    "RW-48": "games/bof3/systems/battle/damage_number_view.hpp",
    "RW-49": "games/bof3/render/audio/spu_synth.cpp",
    "RW-50": "games/bof3/assets/codecs/str.cpp",
}


ACT1_MAGIC_IDS = {1, 2, 3, 4, 6, 8, 9, 10, 12, 13, 15, 17, 20, 21}

KEYWORD_RULES: tuple[tuple[tuple[str, ...], frozenset[str] | None, str], ...] = (
    (("boot/", "sys_load_exe"), None, "games/bof3/assets/import/boot.cpp"),
    (("script_var",), None, "games/bof3/systems/core/scenario_variables.hpp"),
    (("walk",), frozenset({"RW-12"}), "games/bof3/assets/schema/walk_cells.hpp"),
    (
        ("height",),
        frozenset({"RW-08", "RW-12"}),
        "games/bof3/assets/schema/terrain.hpp",
    ),
    (("plchar",), None, "games/bof3/story/data/plchar_programs.cpp"),
    (
        ("batl_ini", "batl_sub", "batl_end"),
        None,
        "games/bof3/story/data/batl_overlays.cpp",
    ),
    (("commu",), None, "games/bof3/systems/field/fairy_village_controller.cpp"),
    (("shisu",), None, "games/bof3/story/adult/parch_shisu.hpp"),
    (
        ("world",),
        frozenset({"RW-44"}),
        "games/bof3/systems/world/world_map_controller.cpp",
    ),
    (("setup",), frozenset({"RW-09"}), "games/bof3/systems/script/setup_stream_vm.cpp"),
    (("mdec", "dct"), None, "games/bof3/assets/codecs/mdec.cpp"),
    (("xa",), frozenset({"RW-50"}), "games/bof3/assets/codecs/xa.cpp"),
    (("spu", "reverb"), None, "games/bof3/render/audio/spu_synth.cpp"),
)


def _resolve_scena(num: int) -> str:
    if num == 0:
        return "games/bof3/story/prologue/scena00.cpp"
    if num == 1:
        return "games/bof3/story/childhood/scena01.cpp"
    if num <= 4:
        return "games/bof3/story/childhood/scena_childhood_early.cpp"
    if num <= 7:
        return "games/bof3/story/childhood/scena_childhood_late.cpp"
    if num <= 12:
        return "games/bof3/story/adult/scena_early_adult.cpp"
    return "games/bof3/story/adult/scena_late_adult.cpp"


def _resolve_overlay_file(low: str, family: str) -> str | None:
    if m := SCENA_NUM_RE.search(low):
        return _resolve_scena(int(m.group(1)))
    if "sce10eff" in low:
        return "games/bof3/story/adult/scena_early_adult.cpp"
    if m := BOSS_NUM_RE.search(low):
        return (
            "games/bof3/story/prologue/boss001.cpp"
            if int(m.group(1)) == 1
            else "games/bof3/story/data/boss_registry.cpp"
        )
    if m := MAGIC_NUM_RE.search(low):
        return (
            "games/bof3/story/childhood/bmagic_act1.cpp"
            if int(m.group(1)) in ACT1_MAGIC_IDS
            else "games/bof3/story/data/bmagic_registry.cpp"
        )
    if (m := AREA_NUM_RE.search(low)) and family in {"RW-11", "RW-45"}:
        if family == "RW-45":
            return "games/bof3/systems/field/fishing_controller.cpp"
        num = int(m.group(1))
        if num < 30:
            return "games/bof3/story/prologue/area_act1.cpp"
        return (
            "games/bof3/story/childhood/area_childhood.cpp"
            if num < 105
            else "games/bof3/story/adult/area_adult.cpp"
        )
    return None


def _resolve_keyword_file(low: str, family: str) -> str | None:
    if "shop" in low and "price" in low:
        return "games/bof3/systems/party/shop_prices.hpp"
    for needles, families, target in KEYWORD_RULES:
        if families is not None and family not in families:
            continue
        if any(n in low for n in needles):
            return target
    return None


def resolve_source_file(leaf: dict[str, Any]) -> str:
    """Resolve the canonical `games/bof3/...` source file for a rewrite leaf."""
    low = str(leaf.get("decomp_ref", "")).lower()
    family = str(leaf.get("family", ""))
    return (
        _resolve_overlay_file(low, family)
        or _resolve_keyword_file(low, family)
        or FAMILY_SOURCE_MAP.get(family, "games/bof3/render/scene/scene_host.cpp")
    )


def _scan_anchors_rg() -> list[tuple[str, int, str]] | None:
    rg = shutil.which("rg")
    if not rg:
        return None
    proc = subprocess.run(
        [
            rg,
            "-n",
            "--no-heading",
            "--color=never",
            "-F",
            "Source:",
            "games/bof3",
            "--glob",
            "*.hpp",
            "--glob",
            "*.h",
            "--glob",
            "*.cpp",
            "--glob",
            "*.c",
            "--glob",
            "!**/tests/**",
        ],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode not in (0, 1):
        return None
    anchors: list[tuple[str, int, str]] = []
    for line in proc.stdout.splitlines():
        parts = line.split(":", 2)
        if len(parts) == 3 and parts[1].isdigit():
            anchors.append((parts[0], int(parts[1]), parts[2].strip()))
    anchors.sort()
    return anchors


def scan_source_anchors() -> list[tuple[str, int, str]]:
    """Collect all `Source:` comment anchors across games/bof3/."""
    if (fast := _scan_anchors_rg()) is not None:
        return fast
    anchors: list[tuple[str, int, str]] = []
    for path in sorted(BOF3_DIR.rglob("*")):
        if (
            not path.is_file()
            or path.suffix not in {".hpp", ".h", ".cpp", ".c"}
            or "tests" in path.parts
        ):
            continue
        rel = str(path.relative_to(ROOT))
        for line_no, line in enumerate(
            path.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1
        ):
            if "Source:" in line and SOURCE_ANCHOR_RE.search(line):
                anchors.append((rel, line_no, line.strip()))
    return anchors


def cmd_write(data: dict[str, Any]) -> int:
    leaves: list[dict[str, Any]] = data["leaves"]
    for leaf in leaves:
        leaf["source_file"] = resolve_source_file(leaf)
    rendered = json.dumps(data, indent=2, ensure_ascii=False) + "\n"
    JSON_PATH.write_text(rendered, encoding="utf-8")
    print(
        f"Updated {JSON_PATH.relative_to(ROOT)} with source_file for {len(leaves)} leaves."
    )
    return cmd_check(data)


def _validate_leaves(leaves: list[dict[str, Any]]) -> tuple[int, int, list[str]]:
    missing_field = 0
    missing_disk = 0
    errors: list[str] = []
    exists_cache: dict[str, bool] = {}
    for leaf in leaves:
        sf = leaf.get("source_file")
        if not isinstance(sf, str) or not sf.startswith("games/bof3/"):
            missing_field += 1
            if len(errors) < 20:
                errors.append(
                    f"{leaf.get('id')}: missing or invalid source_file ({sf!r})"
                )
            continue
        ok = exists_cache.get(sf)
        if ok is None:
            ok = (ROOT / sf).is_file()
            exists_cache[sf] = ok
        if not ok:
            missing_disk += 1
            if len(errors) < 20:
                errors.append(f"{leaf.get('id')}: source_file not found on disk: {sf}")
    return missing_field, missing_disk, errors


def _validate_story_and_ports(
    anchors: list[tuple[str, int, str]],
) -> tuple[int, list[str], list[str]]:
    story_files = [
        p
        for p in sorted((BOF3_DIR / "story").rglob("*"))
        if p.is_file() and p.suffix in {".hpp", ".cpp"} and "tests" not in p.parts
    ]
    anchored_files = {rel for rel, _ln, _txt in anchors}
    missing_story = [
        str(p.relative_to(ROOT))
        for p in story_files
        if str(p.relative_to(ROOT)) not in anchored_files
    ]
    port_errors = [
        f"ports.py {name}: missing {label} {rel}"
        for _img, name, impl, test, _scope in PORTS
        for label, rel in (("impl", impl), ("test", test))
        if not (BOF3_DIR / rel).is_file()
    ]
    return len(story_files), missing_story, port_errors


def cmd_check(data: dict[str, Any]) -> int:
    leaves: list[dict[str, Any]] = data["leaves"]
    missing_field, missing_disk, errors = _validate_leaves(leaves)
    anchors = scan_source_anchors()
    story_count, missing_story, port_errors = _validate_story_and_ports(anchors)

    if errors or missing_story or port_errors:
        for msg in (
            errors
            + [f"missing Source: anchor in {r}" for r in missing_story[:20]]
            + port_errors[:20]
        ):
            print(f"ERROR: {msg}", file=sys.stderr)
        print(
            f"FAIL: {len(leaves) - missing_field - missing_disk}/{len(leaves)} leaves valid, "
            f"{len(anchors)} Source: anchors ({len(missing_story)} story files missing), "
            f"{len(port_errors)} ports.py errors.",
            file=sys.stderr,
        )
        return 1

    print(
        f"OK: {len(leaves)}/{len(leaves)} leaves verified on disk, "
        f"{len(anchors)} Source: anchors across games/bof3/ ({story_count}/{story_count} story files tagged), "
        f"{len(PORTS)}/{len(PORTS)} ports.py entries valid."
    )
    return 0


def _print_section(title: str, rows: list[str]) -> None:
    print(f"--- {title} ({len(rows)} hits) ---")
    for row in rows[:25]:
        print(f"  {row}")
    if len(rows) > 25:
        print(f"  ... ({len(rows) - 25} more)")


def cmd_find(data: dict[str, Any], query: str) -> int:
    q = query.strip().lower()
    if not q:
        print("Empty query.", file=sys.stderr)
        return 2

    leaf_rows = [
        f"{leaf.get('id')} [{leaf.get('family')}] {leaf.get('decomp_ref')} -> {leaf.get('source_file', '<unset>')}"
        for leaf in data["leaves"]
        if q
        in " ".join(
            str(leaf.get(k, ""))
            for k in ("id", "family", "kind", "decomp_ref", "source_file", "note")
        ).lower()
    ]
    port_rows = [
        f"{name} ({image}) -> games/bof3/{impl} [test: games/bof3/{test}] :: {scope}"
        for image, name, impl, test, scope in PORTS
        if q in f"{image} {name} {impl} {test} {scope}".lower()
    ]
    anchor_rows = [
        f"{rel}:{ln}: {txt}"
        for rel, ln, txt in scan_source_anchors()
        if q in rel.lower() or q in txt.lower()
    ]

    print(f"Query: {query!r}")
    _print_section("rewrite_leaves.json", leaf_rows)
    _print_section("source_index/ports.py", port_rows)
    _print_section("Source: anchors", anchor_rows)
    return 0 if (leaf_rows or port_rows or anchor_rows) else 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument(
        "--find", metavar="QUERY", help="Search leaves, ports.py, and Source: anchors"
    )
    group.add_argument(
        "--check",
        action="store_true",
        help="Verify all 974/974 leaves and Source: anchors",
    )
    group.add_argument(
        "--write",
        action="store_true",
        help="Write verified source_file mappings to rewrite_leaves.json",
    )
    args = parser.parse_args(argv)

    data = json.loads(JSON_PATH.read_text(encoding="utf-8"))
    if args.find is not None:
        return cmd_find(data, args.find)
    if args.write:
        return cmd_write(data)
    return cmd_check(data)


if __name__ == "__main__":
    raise SystemExit(main())
