"""Reference route parsing and timeline position helpers."""

import re
from pathlib import Path
from typing import NamedTuple


class Route(NamedTuple):
    flat: str
    flags: list[str]
    shots: dict[str, str]


def _record_route_statement(
    where: str,
    raw: str,
    words: list[str],
    anchor: str,
    offset: int | None,
    lines: list[str],
    flags: list[str],
    shots: dict[str, str],
) -> tuple[str, int | None]:
    statement = words
    if words[0] == "at" and len(words) >= 3 and words[1].isdigit():
        anchor, offset = "", int(words[1])
        statement = words[2:]
    verb, *args = statement
    if verb == "require":
        if not args or set(args) - {"fast-cd-load", "fast-story"}:
            raise ValueError(f"{where}: invalid requirement {args}")
        flags.extend(f"--{arg}" for arg in args)
        return anchor, offset
    if verb == "shot":
        name = " ".join(args)
        if not re.fullmatch("[a-z0-9_]+", name) or name in shots:
            raise ValueError(f"{where}: invalid or duplicate shot {name!r}")
        if offset is None:
            raise ValueError(f"{where}: shot {name} has no known VBlank")
        shots[name] = f"{anchor}+{offset}" if anchor else str(offset)
        return anchor, offset
    if verb not in ("expect", "compare", "digest"):
        # The binary validates input verbs, including new ones.
        lines[-1] = " ".join(words)
        try:
            return advance_position(verb, args, anchor, offset)
        except (ValueError, IndexError) as error:
            raise ValueError(f"{where}: invalid input {raw}") from error
    return anchor, offset


def expand_reference_route(route_path: Path) -> Route:
    """Parse VBlank positions and input directives from an external reference route file."""
    raw = route_path.read_text(encoding="utf-8")
    if raw.startswith("# bof3-replay-v1 "):
        # The external reference executable verifies the rules header and indexes absolute holds.
        # All observation directives are comments so it can play the original file.
        labels = {}
        for line in raw.splitlines():
            if line.startswith("# shot "):
                _, _, tick, label, _ = line.split()
                if (
                    not tick.isdecimal()
                    or label in labels
                    or not re.fullmatch("[a-z0-9_]+", label)
                ):
                    raise ValueError(f"invalid replay marker {line}")
                labels[label] = tick
        return Route(raw, [], labels)
    lines: list[str] = []
    flags: list[str] = []
    shots: dict[str, str] = {}
    anchor = ""
    offset: int | None = 0

    def walk(path: Path, trail: tuple[Path, ...]) -> None:
        nonlocal anchor, offset
        path = path.resolve()
        if path in trail:
            raise ValueError(f"{path}: include cycle")
        for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            where = f"{path}:{number}"
            # Keep quoted step names and one input line per expanded source line.
            words = re.sub(r'("(?:\\.|[^"\\])*")|#.*', r"\1", raw).split()
            if words[:1] == ["include"]:
                if len(words) != 2:
                    raise ValueError(f"{where}: expected include ROUTE")
                target = words[1].removesuffix(".txt") + ".txt"
                walk(path.parent / target, (*trail, path))
                continue
            lines.append("")
            if words:
                anchor, offset = _record_route_statement(
                    where, raw, words, anchor, offset, lines, flags, shots
                )

    walk(route_path, ())
    return Route("\n".join(lines) + "\n", list(dict.fromkeys(flags)), shots)


def advance_position(
    verb: str, args: list[str], anchor: str, offset: int | None
) -> tuple[str, int | None]:
    """An unbounded repeated press leaves time unknown until the next anchor."""
    length = 0
    if verb == "wait" or (verb == "walk" and "until" in args):
        event = args[args.index("until") + 1 :] if "until" in args else args
        if event[0] in ("image", "display"):
            return f"{event[0]}:{event[1]}", 0
        if event[0] == "vblanks":
            length = int(event[1])
    elif verb == "tap":
        length = 8
    elif verb in ("hold", "walk") or (verb == "press" and "every" in args):
        if verb == "press" and "for" not in args:
            return anchor, None
        length = int(args[args.index("for") + 1])
    return anchor, None if offset is None else offset + length


def artifacts(directory: Path) -> set[tuple[Path, int, int, int]]:
    """Identify outputs rewritten by this invocation, even in a reused directory."""
    result = set()
    for path in [directory / "report.json", *directory.glob("*.png")]:
        if path.is_file():
            stat = path.stat()
            result.add((path, stat.st_ino, stat.st_mtime_ns, stat.st_ctime_ns))
    return result
