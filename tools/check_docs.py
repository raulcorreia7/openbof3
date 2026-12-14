#!/usr/bin/env python3
"""Verify all local relative markdown links resolve to existing files in OpenBOF3."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINK_RE = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
SKIP_FILES = {"docs/REWRITE_LEAVES.md"}


def collect_markdown_files() -> list[Path]:
    files: list[Path] = []
    readme = ROOT / "README.md"
    if readme.exists():
        files.append(readme)
    for top in ("docs", "sdk"):
        base = ROOT / top
        if not base.exists():
            continue
        for path in sorted(base.rglob("*.md")):
            rel = path.relative_to(ROOT).as_posix()
            if rel in SKIP_FILES or "third_party" in rel:
                continue
            files.append(path)
    return files


def main() -> int:
    md_files = collect_markdown_files()
    broken: list[str] = []
    links_checked = 0

    for md in md_files:
        text = md.read_text(encoding="utf-8")
        # Strip fenced code blocks so example snippets are not mistaken for broken links.
        in_fence = False
        for line_no, line in enumerate(text.splitlines(), start=1):
            stripped = line.strip()
            if stripped.startswith("```"):
                in_fence = not in_fence
                continue
            if in_fence:
                continue
            for match in LINK_RE.finditer(line):
                target = match.group(1).strip()
                if not target or target.startswith(
                    ("#", "http://", "https://", "mailto:", "file://")
                ):
                    continue
                target_path = target.split("#", 1)[0].strip()
                if not target_path:
                    continue
                links_checked += 1
                resolved = (md.parent / target_path).resolve()
                if not resolved.exists():
                    rel_md = md.relative_to(ROOT).as_posix()
                    broken.append(f"{rel_md}:{line_no}: broken link -> {target}")

    if broken:
        for item in broken:
            print(f"check_docs.py: {item}", file=sys.stderr)
        print(
            f"check_docs.py: {len(broken)} broken link(s) across {len(md_files)} docs ({links_checked} links checked)",
            file=sys.stderr,
        )
        return 1

    print(f"check_docs.py: {len(md_files)} docs clean ({links_checked} links verified)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
