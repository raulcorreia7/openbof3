#!/usr/bin/env python3
"""Synchronize docs/rewrite_leaves.json, docs/REWRITE.md, and docs/REWRITE_LEAVES.md."""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
JSON_PATH = ROOT / "docs" / "rewrite_leaves.json"
DASHBOARD_PATH = ROOT / "docs" / "REWRITE.md"
LEAVES_PATH = ROOT / "docs" / "REWRITE_LEAVES.md"

UNIT_DONE_STATUS = "Unit/Decoder Tested"
INTERACTIVE_DONE_STATUS = "Interactive Playable"

UNIT_TOTAL_RE = re.compile(
    r"^\*\*Unit / Retail-Decoder Parity: \d+ / \d+ leaves \(\d+ / \d+ families\)\*\*$"
)
INTERACTIVE_TOTAL_RE = re.compile(
    r"^\*\*Interactive Playable Runtime: \d+ / \d+ leaves \(\d+ / \d+ families\)\*\*$"
)
FAMILY_ID_RE = re.compile(r"^\[`(RW-\d+)`\]\(REWRITE_LEAVES\.md#rw-\d+\)$")
COUNT_CELL_RE = re.compile(r"^\*\*\d+ / \d+\*\*$")


@dataclass(frozen=True)
class FamilyMeta:
    family_id: str
    title: str
    closure: str
    parity_test: str


def center_cell(text: str, width: int) -> str:
    """Center text inside width matching dprint's table alignment rule."""
    if len(text) + 2 > width:
        return f" {text} "
    pad = width - len(text)
    left = pad // 2
    right = pad - left
    return (" " * left) + text + (" " * right)


def load_ledger(path: Path) -> tuple[dict[str, Any], str]:
    raw = path.read_text(encoding="utf-8")
    data = json.loads(raw)
    if not isinstance(data, dict) or not isinstance(data.get("leaves"), list):
        msg = f"{path}: expected object with a 'leaves' list"
        raise TypeError(msg)
    return data, raw


def sync_json_totals(
    data: dict[str, Any],
) -> tuple[str, dict[str, list[dict[str, Any]]], int, int]:
    leaves: list[dict[str, Any]] = data["leaves"]
    by_family: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for leaf in leaves:
        family = leaf.get("family")
        if not isinstance(family, str) or not family:
            raise ValueError(f"leaf missing valid 'family': {leaf!r}")
        by_family[family].append(leaf)

    total_leaves = len(leaves)
    unit_done = sum(1 for leaf in leaves if leaf.get("status") == UNIT_DONE_STATUS)
    interactive_done = sum(
        1
        for leaf in leaves
        if leaf.get("interactive_status") == INTERACTIVE_DONE_STATUS
    )

    updated = dict(data)
    updated["families"] = len(by_family)
    updated["total_leaves"] = total_leaves
    updated["unit_done_leaves"] = unit_done
    updated["interactive_done_leaves"] = interactive_done
    rendered = json.dumps(updated, indent=2, ensure_ascii=False) + "\n"
    return rendered, dict(by_family), unit_done, interactive_done


def sync_dashboard(
    raw_md: str,
    by_family: dict[str, list[dict[str, Any]]],
    total_leaves: int,
    unit_done_leaves: int,
    interactive_done_leaves: int,
) -> tuple[str, list[FamilyMeta]]:
    family_count = len(by_family)
    unit_done_families = sum(
        1
        for leaves in by_family.values()
        if leaves and all(leaf.get("status") == UNIT_DONE_STATUS for leaf in leaves)
    )
    interactive_done_families = sum(
        1
        for leaves in by_family.values()
        if leaves
        and all(
            leaf.get("interactive_status") == INTERACTIVE_DONE_STATUS for leaf in leaves
        )
    )

    unit_line = (
        f"**Unit / Retail-Decoder Parity: {unit_done_leaves} / {total_leaves} leaves "
        f"({unit_done_families} / {family_count} families)**"
    )
    interactive_line = (
        f"**Interactive Playable Runtime: {interactive_done_leaves} / {total_leaves} leaves "
        f"({interactive_done_families} / {family_count} families)**"
    )

    unit_hits = 0
    interactive_hits = 0
    seen_families: set[str] = set()
    family_order: list[FamilyMeta] = []
    out_lines: list[str] = []
    areas: dict[str, list[str]] = {}

    for line_no, line in enumerate(raw_md.splitlines(), start=1):
        area = re.match(r"^## \d+\. (.*)$", line)
        if area:
            areas[area[1]] = []
        if UNIT_TOTAL_RE.match(line):
            out_lines.append(unit_line)
            unit_hits += 1
            continue
        if INTERACTIVE_TOTAL_RE.match(line):
            out_lines.append(interactive_line)
            interactive_hits += 1
            continue

        if line.startswith("|") and line.endswith("|"):
            parts = line.split("|")
            if len(parts) == 10:
                fam_match = FAMILY_ID_RE.match(parts[1].strip())
                if fam_match:
                    family_id = fam_match.group(1)
                    if family_id in seen_families:
                        raise ValueError(
                            f"{DASHBOARD_PATH}:{line_no}: duplicate family row {family_id}"
                        )
                    if family_id not in by_family:
                        raise ValueError(
                            f"{DASHBOARD_PATH}:{line_no}: family {family_id} missing from {JSON_PATH.name}"
                        )
                    if not COUNT_CELL_RE.match(
                        parts[3].strip()
                    ) or not COUNT_CELL_RE.match(parts[4].strip()):
                        raise ValueError(
                            f"{DASHBOARD_PATH}:{line_no}: unexpected count cell format for {family_id}"
                        )

                    leaves = by_family[family_id]
                    total = len(leaves)
                    unit = sum(
                        1 for leaf in leaves if leaf.get("status") == UNIT_DONE_STATUS
                    )
                    interactive = sum(
                        1
                        for leaf in leaves
                        if leaf.get("interactive_status") == INTERACTIVE_DONE_STATUS
                    )

                    parts[3] = center_cell(f"**{unit} / {total}**", len(parts[3]))
                    parts[4] = center_cell(
                        f"**{interactive} / {total}**", len(parts[4])
                    )
                    out_lines.append("|".join(parts))

                    seen_families.add(family_id)
                    if not areas:
                        raise ValueError(f"{family_id} has no numbered area heading")
                    areas[next(reversed(areas))].append(family_id)
                    family_order.append(
                        FamilyMeta(
                            family_id=family_id,
                            title=parts[2].strip(),
                            closure=parts[5].strip(),
                            parity_test=parts[8].strip(),
                        )
                    )
                    continue

        out_lines.append(line)

    if unit_hits != 1 or interactive_hits != 1:
        raise ValueError(
            f"{DASHBOARD_PATH}: expected 1 unit total line and 1 interactive total line "
            f"(found {unit_hits} and {interactive_hits})"
        )

    missing_in_md = sorted(set(by_family) - seen_families)
    if missing_in_md:
        raise ValueError(
            f"{DASHBOARD_PATH}: families present in {JSON_PATH.name} but missing rows: "
            f"{', '.join(missing_in_md)}"
        )

    trailing_newline = "\n" if raw_md.endswith("\n") else ""
    dashboard = "\n".join(out_lines) + trailing_newline
    start = dashboard.index("<!-- coverage -->") + len("<!-- coverage -->")
    end = dashboard.index("<!-- /coverage -->", start)
    summary = coverage_table(areas, by_family)
    return dashboard[:start] + "\n\n" + summary + "\n\n" + dashboard[end:], family_order


def coverage_table(
    areas: dict[str, list[str]], by_family: dict[str, list[dict[str, Any]]]
) -> str:
    """Keep the per-area backlog derived from the same rows as the family totals."""
    rows = [("Area", "Unit/Decoder", "Interactive Playable", "Open interactive")]
    for name, ids in areas.items():
        if not ids:
            raise ValueError(f"empty area {name}")
        leaves = [leaf for family in ids for leaf in by_family[family]]
        unit = sum(leaf.get("status") == UNIT_DONE_STATUS for leaf in leaves)
        live = sum(
            leaf.get("interactive_status") == INTERACTIVE_DONE_STATUS for leaf in leaves
        )
        total = len(leaves)
        rows.append((name, f"{unit}/{total}", f"{live}/{total}", str(total - live)))
    widths = [max(map(len, column)) for column in zip(*rows, strict=True)]
    rows.insert(1, tuple("-" * width for width in widths))
    return "\n".join(
        "| "
        + " | ".join(
            value.ljust(width) for value, width in zip(row, widths, strict=True)
        )
        + " |"
        for row in rows
    )


def render_leaves_markdown(
    by_family: dict[str, list[dict[str, Any]]],
    family_order: list[FamilyMeta],
    total_leaves: int,
    unit_done_leaves: int,
    interactive_done_leaves: int,
) -> str:
    lines = [
        "# OpenBOF Complete Mechanically Generated Rewrite Leaves (`REWRITE_LEAVES.md`)",
        "",
        (
            f"**Unit / Retail-Decoder Parity: {unit_done_leaves} / {total_leaves} leaves** · "
            f"**Interactive Playable Runtime: {interactive_done_leaves} / {total_leaves} leaves** "
            f"(back to {len(family_order)}-family dashboard: [`REWRITE.md`](REWRITE.md))"
        ),
        "",
    ]

    for meta in family_order:
        leaves = by_family[meta.family_id]
        total = len(leaves)
        unit = sum(1 for leaf in leaves if leaf.get("status") == UNIT_DONE_STATUS)
        interactive = sum(
            1
            for leaf in leaves
            if leaf.get("interactive_status") == INTERACTIVE_DONE_STATUS
        )
        lines.append(f"## {meta.family_id}")
        lines.append("")
        lines.append(
            f"**{meta.title}** — Unit/Decoder: `{unit} / {total}` · "
            f"Interactive Playable: `{interactive} / {total}` · "
            f"Closure: `{meta.closure}` · Parity test: {meta.parity_test}"
        )
        lines.append("")
        lines.append(
            "| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | "
            "Interactive Runtime | Parity Test |"
        )
        lines.append("| --- | --- | --- | --- | --- | --- |")
        for leaf in leaves:
            lines.append(
                f"| `{leaf['id']}` | `{leaf['kind']}` | `{leaf['decomp_ref']}` | "
                f"{leaf['status']} | {leaf['interactive_status']} | `{leaf['parity_test']}` |"
            )
        lines.append("")

    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(
        description=(
            "Synchronize rewrite ledger totals and leaf tables from docs/rewrite_leaves.json "
            "into docs/REWRITE.md and docs/REWRITE_LEAVES.md."
        )
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--check",
        action="store_true",
        help="Exit 1 if any ledger file would change without modifying files.",
    )
    mode.add_argument(
        "--write",
        action="store_true",
        help="Update ledger files in place (default).",
    )
    args = parser.parse_args()

    try:
        data, orig_json = load_ledger(JSON_PATH)
        new_json, by_family, unit_done, interactive_done = sync_json_totals(data)
        total_leaves = len(data["leaves"])

        orig_dashboard = DASHBOARD_PATH.read_text(encoding="utf-8")
        new_dashboard, family_order = sync_dashboard(
            orig_dashboard, by_family, total_leaves, unit_done, interactive_done
        )

        orig_leaves = (
            LEAVES_PATH.read_text(encoding="utf-8") if LEAVES_PATH.exists() else ""
        )
        new_leaves = render_leaves_markdown(
            by_family, family_order, total_leaves, unit_done, interactive_done
        )
    except (OSError, ValueError, TypeError, KeyError) as err:
        print(f"sync_rewrite_ledger.py: error: {err}", file=sys.stderr)
        return 1

    targets = [
        (JSON_PATH, orig_json, new_json),
        (DASHBOARD_PATH, orig_dashboard, new_dashboard),
        (LEAVES_PATH, orig_leaves, new_leaves),
    ]
    changed = [path for path, old, new in targets if old != new]

    if args.check:
        if changed:
            for path in changed:
                print(
                    f"sync_rewrite_ledger.py: out of sync: {path.relative_to(ROOT)}",
                    file=sys.stderr,
                )
            return 1
        print(
            f"sync_rewrite_ledger.py: clean "
            f"(unit {unit_done}/{total_leaves}, interactive {interactive_done}/{total_leaves}, "
            f"{len(by_family)} families)"
        )
        return 0

    for path, old, new in targets:
        if old != new:
            path.write_text(new, encoding="utf-8")
            print(f"sync_rewrite_ledger.py: updated {path.relative_to(ROOT)}")

    if not changed:
        print(
            f"sync_rewrite_ledger.py: already up to date "
            f"(unit {unit_done}/{total_leaves}, interactive {interactive_done}/{total_leaves}, "
            f"{len(by_family)} families)"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
