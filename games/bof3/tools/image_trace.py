"""Reconcile ordered residency changes with the two replay observers."""

import argparse
import hashlib
import re
import sys
from pathlib import Path

IMAGE = re.compile(r"[a-z0-9_]+(?:/[a-z0-9_]+)*")


def _validate_residency_event(
    event: object, previous: int, ticks: int
) -> tuple[int, str]:
    if not isinstance(event, list) or len(event) != 2:
        raise ValueError(f"invalid residency event {event!r}")
    tick, op = event
    if (
        type(tick) is not int
        or not 1 <= tick <= ticks
        or tick < previous
        or (not previous and tick != 1)
    ):
        raise ValueError(f"invalid residency tick {tick!r}")
    if not isinstance(op, str) or not IMAGE.fullmatch(op[1:]) or op[0] not in "+-":
        raise ValueError(f"invalid residency operation {op!r}")
    return tick, op


def _apply_residency_op(
    resident: list[str], first: dict[str, int], op: str, tick: int
) -> None:
    name = op[1:]
    if op[0] == "+":
        if name in resident:
            raise ValueError(f"duplicate resident image {name} at tick {tick}")
        resident.append(name)
        first.setdefault(name, tick)
        return
    if name not in resident:
        raise ValueError(f"eviction of absent image {name} at tick {tick}")
    resident.remove(name)


def timeline(
    events: list, ticks: int, stacks: list[list[str]] | None = None
) -> tuple[list, list]:
    """The client sees the last resident after each tick. Reference observer reports first installs."""
    if not isinstance(events, list) or not events:
        raise ValueError("missing image residency timeline")
    resident: list[str] = []
    first: dict[str, int] = {}
    tops: list[list] = []
    previous = 0
    for index, event in enumerate(events):
        tick, op = _validate_residency_event(event, previous, ticks)
        # A same-tick replacement may momentarily empty the stack between the two callbacks.
        if previous and tick != previous:
            if not resident:
                raise ValueError(f"no resident image at tick {previous}")
            tops.append([previous, resident[-1]])
        previous = tick
        _apply_residency_op(resident, first, op, tick)
        if stacks is not None and stacks[index] != resident:
            raise ValueError(f"incorrect image stack after {op} at tick {tick}")
    if not resident:
        raise ValueError("no resident image on the last tick")
    tops.append([previous, resident[-1]])
    return tops, [[tick, name] for name, tick in first.items()]


def compare(reference: Path, client: Path) -> list:
    """Compare every event, including reset, execution and pending transfer fields."""
    data = reference.read_bytes()
    if data != client.read_bytes():
        raise ValueError("overlay traces differ")
    events, stacks = [], []
    for line_number, row in enumerate(data.decode("ascii").splitlines(), 1):
        tick, event, image, reset, active, pending, *stack = row.split("\t")
        if (
            not re.fullmatch(r"[1-9][0-9]*", tick)
            or event not in {"activate", "evict"}
            or reset not in {"0", "1"}
            or (event == "evict" and reset != "0")
            or any(
                name != "-" and not IMAGE.fullmatch(name) for name in (active, pending)
            )
        ):
            raise ValueError(f"invalid overlay event on line {line_number}")
        events.append([int(tick), ("+" if event == "activate" else "-") + image])
        stacks.append(stack)
    timeline(events, events[-1][0] if events else 0, stacks)
    return events


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("openbof", type=Path)
    args = parser.parse_args()
    try:
        events = compare(args.reference, args.openbof)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    print("# residency = [")
    for tick, op in events:
        print(f'#   [{tick}, "{op}"],')
    print("# ]")
    print(hashlib.sha256(args.reference.read_bytes()).hexdigest(), file=sys.stderr)


if __name__ == "__main__":
    main()
