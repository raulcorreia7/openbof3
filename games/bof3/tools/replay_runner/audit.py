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


def _verify_trial_reports(
    out: Path, case: dict, trial: dict, summary: dict, client: dict
) -> None:
    if (
        summary["ok"] is not True
        or summary["failures"]
        or summary["reference"]["returncode"]
        or summary["openbof"] != client
        or client["returncode"]
        or client.get("frame_errors")
        or trial["failures"]
        or trial_result(out, case, traced="reference.tsv" in trial["outputs"]) != trial
    ):
        raise ValueError("failed trial or changed artifacts")


def _verify_trial_commands(client: dict, case: dict, commands: list[str]) -> None:
    from parity.checks import check_checkpoints

    ticks = list(itertools.accumulate(int(line.split()[1]) for line in commands))
    if (
        client["frame_count"] != len(ticks)
        or client["command_count"] != len(ticks)
        or [t for t, _, _ in client["timeline"]] != ticks
        or client["checkpoints"].keys() != case["markers"].keys()
        or check_checkpoints(client["checkpoints"], expected_checkpoints(case))
    ):
        raise ValueError("command or checkpoint mismatch")


def audit_trial(out: Path, case: dict, commands: list[str], trial: dict) -> None:
    """Rebuild the result from a saved trial. Never follow paths named in its JSON."""
    from parity.checks import compare_audio

    if out.is_symlink() or any(
        p.is_symlink()
        for p in (out / "reference", out / "openbof", out / "openbof/profile")
    ):
        raise ValueError("trial directories must be local")
    summary = json.loads((out / "summary.json").read_text())
    reference = json.loads((out / "reference/report.json").read_text())
    client = json.loads((out / "openbof/report.json").read_text())
    _verify_trial_reports(out, case, trial, summary, client)
    _verify_trial_commands(client, case, commands)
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


def _validate_capture_outputs(
    out: Path, case: dict, outputs: dict, shots: list[tuple[int, str]]
) -> None:
    originals = {f"openbof/{name}.png" for name in case["markers"]} | {
        f"reference/{path}" for _, path in shots
    }
    if {key for key in outputs if key.endswith(".png")} != originals or any(
        (out / path).is_symlink() for path in originals
    ):
        raise ValueError("unexpected PNG in trial")


def _check_capture_manifest(
    out: Path,
    case: dict,
    outputs: dict,
    artifacts: list,
    comparisons: list,
) -> list[tuple[str, str, int, int]]:
    shots = sorted((tick, f"shot-{tick}.png") for tick, _ in case["markers"].values())
    if sorted((s["vblank"], Path(s["path"]).name) for s in artifacts) != shots:
        raise ValueError("reference captures do not match shot ticks")
    pairs = sorted(
        (
            Path(p["openbof"]).stem,
            Path(p["reference"]).name,
            p["reference_tick"],
            int(p["openbof_tick"]),
        )
        for p in comparisons
        if p["identical"] is True
    )
    expected = sorted(
        (name, f"shot-{tick}.png", tick, tick)
        for name, (tick, _) in case["markers"].items()
    )
    _validate_capture_outputs(out, case, outputs, shots)
    if pairs != expected or len(pairs) != len(comparisons):
        raise ValueError("mismatched or missing comparisons")
    return expected


def audit_captures(
    out: Path, case: dict, outputs: dict, artifacts: list, comparisons: list
) -> None:
    """Bind the original captures to the exact recording tick before comparing pixels."""
    from parity.png import decode_png_rgba

    expected = _check_capture_manifest(out, case, outputs, artifacts, comparisons)
    for name, reference_name, _, _ in expected:
        first = decode_png_rgba(out / "reference" / reference_name)
        second = decode_png_rgba(out / "openbof" / f"{name}.png")
        if first != second or list(first[:2]) != case["dimensions"]:
            raise ValueError(f"{name} capture differs")


def _resolve_evidence_route(evidence: dict, route: Path | None) -> tuple[str, Path]:
    name = evidence["case"]
    if not re.fullmatch(r"[a-z0-9_-]+", name):
        raise ValueError("invalid case name")
    if route is None:
        return name, REPLAYS / f"{name}.replay"
    if route.stem != name:
        raise ValueError(f"{name} does not match {route.name}")
    return name, route


def _validate_evidence_metadata(
    evidence: dict, root: Path, route: Path, case: dict, commands: list[str]
) -> None:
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
        for key in ("openbof", "game.so", "bof3_importer.so")
    ):
        raise ValueError("missing build identity")


def audit_file(path: Path, route: Path | None = None) -> None:
    evidence = json.loads(path.read_text())
    root = path.parent
    _, route = _resolve_evidence_route(evidence, route)
    parameters = evidence["parameters"]
    if not isinstance(parameters, dict):
        raise TypeError("invalid recording parameters")
    through = parameters.get("through")
    if evidence.get("through") != through:
        raise ValueError("recording scope changed")
    case, commands = recording(route, through)
    _validate_evidence_metadata(evidence, root, route, case, commands)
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
        if evidence.get("traced", False) != ("reference.tsv" in trial["outputs"]):
            raise ValueError("missing or unexpected image trace")
        if trial["flat_route"] != evidence["files"][route.name]:
            raise ValueError("recorded reference input changed")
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
