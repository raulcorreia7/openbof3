#!/usr/bin/env python3
"""Verify local relative markdown links and #anchor fragments in OpenBOF3 docs."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINK_RE = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*#*\s*$")
MD_INLINE_LINK_RE = re.compile(r"\[([^\]]+)\]\([^)]+\)")
SKIP_FILES = {"docs/REWRITE_LEAVES.md"}


def collect_markdown_files() -> list[Path]:
    files: list[Path] = []
    for extra in ("README.md", "AGENTS.md", "tools/cook/ASSET_SPEC.md"):
        path = ROOT / extra
        if path.is_file():
            files.append(path)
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


def slugify_heading(text: str) -> str:
    """Compute a GitHub-style markdown heading anchor slug."""
    plain = MD_INLINE_LINK_RE.sub(r"\1", text)
    plain = plain.replace("`", "").strip().lower()
    out: list[str] = []
    for ch in plain:
        if ch.isalnum() or ch in ("_", "-"):
            out.append(ch)
        elif ch.isspace():
            out.append("-")
    return "".join(out)


def collect_anchors(md: Path, cache: dict[Path, set[str]]) -> set[str]:
    resolved = md.resolve()
    if resolved in cache:
        return cache[resolved]
    anchors: set[str] = set()
    counts: dict[str, int] = {}
    in_fence = False
    for line in resolved.read_text(encoding="utf-8").splitlines():
        if line.strip().startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        match = HEADING_RE.match(line)
        if not match:
            continue
        slug = slugify_heading(match.group(2))
        if not slug:
            continue
        seen = counts.get(slug, 0)
        counts[slug] = seen + 1
        anchors.add(slug if seen == 0 else f"{slug}-{seen}")
    cache[resolved] = anchors
    return anchors


def _check_link(
    md: Path,
    rel_md: str,
    line_no: int,
    target: str,
    anchor_cache: dict[Path, set[str]],
) -> str | None:
    if "#" in target:
        target_path, fragment = (part.strip() for part in target.split("#", 1))
    else:
        target_path, fragment = target, ""
    resolved = (md.parent / target_path).resolve() if target_path else md.resolve()
    if not resolved.exists():
        return f"{rel_md}:{line_no}: broken link -> {target}"
    if (
        fragment
        and resolved.is_file()
        and resolved.suffix.lower() == ".md"
        and fragment not in collect_anchors(resolved, anchor_cache)
    ):
        return f"{rel_md}:{line_no}: broken anchor -> {target}"
    return None


def _check_markdown_file(
    md: Path, anchor_cache: dict[Path, set[str]]
) -> tuple[int, list[str]]:
    text = md.read_text(encoding="utf-8")
    # Strip fenced code blocks so example snippets are not mistaken for broken links.
    in_fence = False
    rel_md = md.relative_to(ROOT).as_posix()
    broken: list[str] = []
    links_checked = 0
    for line_no, line in enumerate(text.splitlines(), start=1):
        if line.strip().startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        for match in LINK_RE.finditer(line):
            target = match.group(1).strip()
            if not target or target.startswith(
                ("http://", "https://", "mailto:", "file://")
            ):
                continue
            links_checked += 1
            error = _check_link(md, rel_md, line_no, target, anchor_cache)
            if error is not None:
                broken.append(error)
    return links_checked, broken


def main() -> int:
    md_files = collect_markdown_files()
    broken: list[str] = []
    anchor_cache: dict[Path, set[str]] = {}
    links_checked = 0

    for md in md_files:
        count, errors = _check_markdown_file(md, anchor_cache)
        links_checked += count
        broken.extend(errors)

    if broken:
        for item in broken:
            print(f"check_docs.py: {item}", file=sys.stderr)
        print(
            f"check_docs.py: {len(broken)} broken link/anchor(s) across {len(md_files)} docs ({links_checked} links checked)",
            file=sys.stderr,
        )
        return 1

    print(
        f"check_docs.py: {len(md_files)} docs clean ({links_checked} links & anchors verified)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
