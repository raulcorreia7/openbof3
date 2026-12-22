"""Replay recording parsing and client timeline validation."""

import hashlib
import itertools
import re
import tomllib
from pathlib import Path

import image_trace

from .model import BUTTONS, VANILLA


def digest(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def resident_top_at(tops: list, tick: int) -> str | None:
    top = None
    for at, image in tops:
        if at > tick:
            break
        top = image
    return top


def recording(path: Path, through: str | None = None) -> tuple[dict, list[str]]:
    """Compile the native Enhanced replay into bounded OpenBOF controller spans.

    Each hold starts after the named number of ticks. Observations sample the
    completed tick before the next button change, including during idle gaps.
    A partial run stops at the named shot marker and drops later expectations.
    """
    header, *lines = path.read_text().splitlines()
    if header != VANILLA:
        raise ValueError("this provider requires the exact vanilla recording rules")
    metadata = []
    markers = {}
    shots = {}
    changes = {0: "none"}
    end = 0
    for line in lines:
        if not line:
            continue
        if line.startswith("# shot "):
            _, _, tick, label, area = line.split()
            at = int(tick)
            if not re.fullmatch("[a-z0-9_]+", label) or label in markers or at in shots:
                raise ValueError(f"invalid or duplicate shot {line}")
            markers[label] = [at, area]
            shots[at] = label
        elif line.startswith("# "):
            metadata.append(line[2:])
        else:
            hold = re.fullmatch(
                r"at ([0-9]+) hold ([a-z0-9 ]+) for ([1-9][0-9]*)", line
            )
            if not hold or int(hold[1]) < end:
                raise ValueError(f"invalid or overlapping hold {line}")
            start = int(hold[1])
            keys = hold[2].split()
            if not keys or len(set(keys)) != len(keys) or set(keys) - BUTTONS.keys():
                raise ValueError(f"unsupported button chord {line}")
            changes[start] = "+".join(BUTTONS[k] for k in keys)
            end = start + int(hold[3])
            changes[end] = "none"
    case = tomllib.loads("\n".join(metadata))
    policy = {
        "version": 1,
        "serial": "SLUS-00422",
        "tick_rate": [53693175, 897619],
        "soak_seed": 0,
        "dimensions": [1280, 960],
        "audio_rate": 44100,
    }
    if any(type(case.get(k)) is not type(v) or case[k] != v for k, v in policy.items()):
        raise ValueError(
            "unsupported replay version, disc, clock, seed or output format"
        )
    allowed = {
        "track_sha256",
        "ticks",
        "pcm_sha256",
        "start",
        "images",
        "residency",
        "cards",
        "final_cards",
        "provenance",
    }
    if unexpected := case.keys() - policy.keys() - allowed:
        raise ValueError(f"unsupported replay parameters {sorted(unexpected)}")
    if ("images" in case) == ("residency" in case):
        raise ValueError("provide exactly one of images or residency")
    if case["start"] not in ("blank", "camp", "cards") or len(
        case.get("cards", [])
    ) != (0 if case["start"] == "blank" else 2):
        raise ValueError("inconsistent initial card state")
    if "track_sha256" not in case:
        raise ValueError("missing track hashes")
    for key in ("track_sha256", "cards", "final_cards"):
        if key in case and (
            len(case[key]) != 2
            or not all(re.fullmatch("[a-f0-9]{64}", value) for value in case[key])
        ):
            raise ValueError(f"invalid {key} digest list")
    if not re.fullmatch("[a-f0-9]{64}", case["pcm_sha256"]):
        raise ValueError("invalid PCM digest")
    ticks = case["ticks"]
    if type(ticks) is not int or ticks <= 0:
        raise ValueError("invalid recording duration")
    if not shots or end > ticks or min(shots) <= 0 or max(shots) > ticks:
        raise ValueError("missing observations or events outside recording")
    if "residency" in case:
        resident_tops, case["images"] = image_trace.timeline(case["residency"], ticks)
        case["resident_tops"] = resident_tops
        for label, (tick, area) in markers.items():
            if resident_top_at(resident_tops, tick) != area:
                raise ValueError(f"shot {label} names stale resident image {area!r}")
        timeline_ticks = [tick for tick, _ in resident_tops]
    else:
        image_ticks = [at for at, _ in case["images"]]
        if (
            not image_ticks
            or any(a >= b for a, b in itertools.pairwise(image_ticks))
            or image_ticks[0] != 1
            or any(
                type(t) is not int or not isinstance(area, str) or not area
                for t, area in case["images"]
            )
            or image_ticks[-1] > ticks
        ):
            raise ValueError("invalid image timeline")
        for label, (tick, area) in markers.items():
            if not any(t <= tick and image == area for t, image in case["images"]):
                raise ValueError(f"shot {label} names an image that has not loaded yet")
        timeline_ticks = image_ticks
    if through is not None:
        if not isinstance(through, str) or through not in markers:
            raise ValueError(f"unknown through marker {through!r}")
        cutoff = markers[through][0]
        markers = {
            label: marker for label, marker in markers.items() if marker[0] <= cutoff
        }
        shots = {at: label for at, label in shots.items() if at <= cutoff}
        changes = {at: chord for at, chord in changes.items() if at <= cutoff}
        for key in ("residency", "resident_tops", "images"):
            if key in case:
                case[key] = [event for event in case[key] if event[0] <= cutoff]
        timeline_ticks = [at for at in timeline_ticks if at <= cutoff]
        case["ticks"] = cutoff
        case["through"] = through
        case["pcm_sha256"] = None
        case["final_cards"] = None
        ticks = cutoff
    previous = 0
    buttons = "none"
    commands = []
    for at in sorted({ticks, *shots, *timeline_ticks, *changes} - {0}):
        while previous < at:
            length = min(36000, at - previous)
            if previous in changes:
                buttons = changes[previous]
            previous += length
            marker = " " + shots[previous] if previous in shots else ""
            commands.append(f"{buttons} {length}{marker}")
    return dict(case, markers=markers, rules=header), commands


def check_client_timeline(observed: list, case: dict) -> list[dict]:
    """Validate ordered samples, stub counts and resident images at command boundaries."""
    failures: list[dict] = []
    if (
        not observed
        or observed[0][0] < 1
        or observed[-1][0] != case["ticks"]
        or any(a[0] >= b[0] for a, b in itertools.pairwise(observed))
        or any(stubs for _, _, stubs in observed)
    ):
        failures.append(
            {"error": "client timeline incomplete, non-increasing, or invoked a stub"}
        )
    if "residency" in case:
        changes = dict(case["resident_tops"])
        expected = None
        for tick, area, _ in observed:
            expected = changes.pop(tick, expected)
            if area != expected:
                failures.append(
                    {
                        "error": "unexpected resident top",
                        "tick": tick,
                        "expected": expected,
                        "actual": area,
                    }
                )
                break
        if changes:
            failures.append(
                {"error": "missing residency event tick", "tick": min(changes)}
            )
        return failures
    # Enhanced records activations. OpenBOF reports the last *resident* image.
    # An unload can expose an earlier image without another activation.
    transitions = dict(case["images"])
    resident = []
    for tick, area, _ in observed:
        if tick in transitions:
            image = transitions.pop(tick)
            if image in resident:
                resident.remove(image)
            resident.append(image)
        elif area in resident:
            del resident[resident.index(area) + 1 :]
        if not resident or area != resident[-1]:
            failures.append(
                {"error": "unexpected installed image", "tick": tick, "actual": area}
            )
            break
    if transitions:
        failures.append({"error": "missing image transition", "tick": min(transitions)})
    return failures


def expected_checkpoints(case: dict) -> dict:
    return {
        label: {
            "mode": "Session",
            "ticks": tick,
            "area": area,
            "stubs": 0,
            "sample_rate": case["audio_rate"],
        }
        for label, (tick, area) in case["markers"].items()
    }
