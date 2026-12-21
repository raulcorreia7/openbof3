"""Offline evidence auditing for saved replay trials."""

import itertools
import json
import re
import struct
import sys
import wave
import zlib
from pathlib import Path

from .model import ENVIRONMENT, REPLAYS, ROOT
from .recording import digest, expected_checkpoints, recording
from .trial import trial_result


def audit_trial(out: Path, case: dict, commands: list[str], trial: dict) -> None:
    """Rebuild the result from a saved trial. Never follow paths named in its JSON."""
    from verify_parity import check_checkpoints, compare_audio

    if out.is_symlink() or any(
        p.is_symlink()
        for p in (out / "enhanced", out / "openbof", out / "openbof/profile")
    ):
        raise ValueError("trial directories must be local")
    summary = json.loads((out / "summary.json").read_text())
    reference = json.loads((out / "enhanced/report.json").read_text())
    client = json.loads((out / "openbof/report.json").read_text())
    if (
        summary["ok"] is not True
        or summary["failures"]
        or summary["enhanced"]["returncode"]
        or summary["openbof"] != client
        or client["returncode"]
        or client.get("frame_errors")
        or trial["failures"]
        or trial_result(out, case, traced="enhanced.tsv" in trial["outputs"]) != trial
    ):
        raise ValueError("failed trial or changed artifacts")
    ticks = list(itertools.accumulate(int(line.split()[1]) for line in commands))
    if (
        client["frame_count"] != len(ticks)
        or client["command_count"] != len(ticks)
        or [t for t, _, _ in client["timeline"]] != ticks
        or client["checkpoints"].keys() != case["markers"].keys()
        or check_checkpoints(client["checkpoints"], expected_checkpoints(case))
    ):
        raise ValueError("command or checkpoint mismatch")
    audio = compare_audio(out, case["audio_rate"])
    if audio != trial["audio"] or audio["first_different_frame"] is not None:
        raise ValueError("PCM changed")
    audit_captures(
        out,
        case,
        trial["outputs"],
        reference["artifacts"]["shots"],
        summary["comparisons"],
    )


def audit_captures(
    out: Path, case: dict, outputs: dict, artifacts: list, comparisons: list
) -> None:
    """Bind the original captures to the exact recording tick before comparing pixels."""
    from verify_parity import decode_png_rgba

    shots = sorted((tick, f"shot-{tick}.png") for tick, _ in case["markers"].values())
    if sorted((s["vblank"], Path(s["path"]).name) for s in artifacts) != shots:
        raise ValueError("reference captures do not match shot ticks")
    pairs = sorted(
        (
            Path(p["openbof"]).stem,
            Path(p["enhanced"]).name,
            p["enhanced_tick"],
            int(p["openbof_tick"]),
        )
        for p in comparisons
        if p["identical"] is True
    )
    expected = sorted(
        (name, f"shot-{tick}.png", tick, tick)
        for name, (tick, _) in case["markers"].items()
    )
    originals = {f"openbof/{name}.png" for name in case["markers"]} | {
        f"enhanced/{path}" for _, path in shots
    }
    if {key for key in outputs if key.endswith(".png")} != originals or any(
        (out / path).is_symlink() for path in originals
    ):
        raise ValueError("unexpected PNG in trial")
    if pairs != expected or len(pairs) != len(comparisons):
        raise ValueError("mismatched or missing comparisons")
    for name, reference_name, _, _ in expected:
        first = decode_png_rgba(out / "enhanced" / reference_name)
        second = decode_png_rgba(out / "openbof" / f"{name}.png")
        if first != second or list(first[:2]) != case["dimensions"]:
            raise ValueError(f"{name} capture differs")


def audit_file(path: Path, route: Path | None = None) -> None:
    evidence = json.loads(path.read_text())
    root = path.parent
    name = evidence["case"]
    if not re.fullmatch(r"[a-z0-9_-]+", name):
        raise ValueError("invalid case name")
    if route is None:
        route = REPLAYS / f"{name}.replay"
    elif route.stem != name:
        raise ValueError(f"{name} does not match {route.name}")
    parameters = evidence["parameters"]
    if not isinstance(parameters, dict):
        raise TypeError("invalid recording parameters")
    through = parameters.get("through")
    if evidence.get("through") != through:
        raise ValueError("recording scope changed")
    case, commands = recording(route, through)
    inputs = root / "commands.txt"
    if (
        evidence["parameters"] != case
        or evidence["environment"] != ENVIRONMENT
        or type(evidence["capture_only"]) is not bool
        or evidence["track_sha256"] != case["track_sha256"]
        or evidence["files"][route.name] != digest(route)
        or evidence["files"][inputs.name] != digest(inputs)
        or inputs.read_text() != "\n".join(commands) + "\n"
    ):
        raise ValueError("recording, commands or run settings changed")
    if not evidence["openbof"] or not all(
        re.fullmatch(r"[a-f0-9]{64}", evidence["files"][key])
        for key in ("openbof", "game.so", "game_session.so", "libbof3_transition.so")
    ):
        raise ValueError("missing build identity")
    for key in ("decomp", "enhanced"):
        if not re.fullmatch(r"[0-9a-f]{40}", evidence["provider"][key]):
            raise ValueError(f"missing provider identity for {key}")
    trials = evidence["trials"]
    if (
        evidence["exact"] is not True
        or evidence["repeatable"] is not True
        or len(trials) < 2
        or any(t != trials[0] for t in trials)
    ):
        raise ValueError("requires at least two identical, exact trials")
    for index, trial in enumerate(trials):
        out = root / str(index)
        if evidence.get("traced", False) != ("enhanced.tsv" in trial["outputs"]):
            raise ValueError("missing or unexpected image trace")
        if trial["flat_route"] != evidence["files"][route.name]:
            raise ValueError("recorded Enhanced input changed")
        audit_trial(out, case, commands, trial)
    print(f"{path} passed {len(trials)} trials on {evidence['openbof']}")


def audit(paths: list[Path], route: Path | None = None) -> int:
    if str(ROOT / "tools") not in sys.path:
        sys.path.insert(0, str(ROOT / "tools"))
    failed = False
    for path in paths:
        try:
            audit_file(path, route)
        except (
            AttributeError,
            KeyError,
            ValueError,
            TypeError,
            IndexError,
            OSError,
            EOFError,
            wave.Error,
            zlib.error,
            struct.error,
        ) as error:
            print(f"{path} failed: {error}", file=sys.stderr)
            failed = True
    return int(failed)
