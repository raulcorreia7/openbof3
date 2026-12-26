"""Checkpoint, audio, capture and parity-run validators."""

import argparse
import hashlib
import json
import struct
import sys
import wave
import zlib
from pathlib import Path
from typing import Any

from .png import compare_pngs
from .runners import run_openbof, run_reference


DEFAULT_ORACLE_EXACT_KEYS: tuple[str, ...] = (
    "rng",
    "area",
    "scene",
    "step",
    "flags_crc",
    "party_hp",
    "party_ap",
    "party_xp",
    "inv_crc",
    "damage_log",
)
DEFAULT_ORACLE_FLOAT_KEYS: tuple[str, ...] = ("x", "y", "z", "camera_yaw")


def compare_oracle_traces(
    reference_frames: list[dict[str, Any]],
    candidate_frames: list[dict[str, Any]],
    *,
    exact_keys: tuple[str, ...] = DEFAULT_ORACLE_EXACT_KEYS,
    float_keys: tuple[str, ...] = DEFAULT_ORACLE_FLOAT_KEYS,
    pos_eps: float = 0.01,
) -> dict[str, Any]:
    """Compare per-tick oracle digests between reference and candidate traces."""
    mismatches: list[dict[str, Any]] = []
    shared = min(len(reference_frames), len(candidate_frames))
    for tick_idx in range(shared):
        ref = reference_frames[tick_idx]
        cand = candidate_frames[tick_idx]
        for key in exact_keys:
            if key not in ref and key not in cand:
                continue
            if ref.get(key) != cand.get(key):
                mismatches.append(
                    {
                        "tick": tick_idx,
                        "field": key,
                        "expected": ref.get(key),
                        "actual": cand.get(key),
                    }
                )
        for key in float_keys:
            if key not in ref and key not in cand:
                continue
            if key not in ref or key not in cand:
                mismatches.append(
                    {
                        "tick": tick_idx,
                        "field": key,
                        "expected": ref.get(key),
                        "actual": cand.get(key),
                    }
                )
                continue
            diff = abs(float(cand[key]) - float(ref[key]))
            if diff > pos_eps:
                mismatches.append(
                    {
                        "tick": tick_idx,
                        "field": key,
                        "expected": ref[key],
                        "actual": cand[key],
                        "diff": diff,
                    }
                )
        if mismatches:
            break
    if not mismatches and len(reference_frames) != len(candidate_frames):
        mismatches.append(
            {
                "tick": shared,
                "field": "frame_count",
                "expected": len(reference_frames),
                "actual": len(candidate_frames),
            }
        )
    return {
        "ok": not mismatches,
        "compared_ticks": shared,
        "first_divergent_tick": mismatches[0]["tick"] if mismatches else None,
        "mismatches": mismatches,
    }


def check_checkpoints(
    actual: dict[str, dict[str, str]], expected: dict[str, dict[str, Any]]
) -> list[dict[str, Any]]:
    """Verify openbof FRAME checkpoints against expected field values and tolerances."""
    failures: list[dict[str, Any]] = []
    for shot, rules in expected.items():
        if shot not in actual:
            failures.append({"shot": shot, "error": "missing checkpoint"})
            continue
        state = actual[shot]
        for key, want in rules.items():
            if key in ("x_tol", "z_tol"):
                continue
            if key not in state:
                failures.append(
                    {"shot": shot, "field": key, "expected": want, "actual": None}
                )
                continue
            if key in ("x", "z") and f"{key}_tol" in rules:
                diff = abs(float(state[key]) - float(want))
                if diff > float(rules[f"{key}_tol"]):
                    failures.append(
                        {
                            "shot": shot,
                            "field": key,
                            "expected": want,
                            "actual": state[key],
                        }
                    )
            elif str(state[key]) != str(want):
                failures.append(
                    {"shot": shot, "field": key, "expected": want, "actual": state[key]}
                )
    return failures


def compare_audio(directory: Path, rate: int) -> dict[str, Any]:
    """Compare pre-device stereo samples, including silence, length and stereo order."""
    left, right = hashlib.sha256(), hashlib.sha256()
    offset = 0
    mismatch = None
    with (
        wave.open(str(directory / "reference.wav"), "rb") as wav,
        (directory / "openbof.pcm").open("rb") as raw,
    ):
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (rate, 2, 2):
            raise ValueError(f"expected stereo S16 at {rate} Hz")
        while True:
            a = wav.readframes(16384)
            b = raw.read(65536)
            if not a and not b:
                break
            if mismatch is None and a != b:
                i = next(
                    (i for i, (l, r) in enumerate(zip(a, b)) if l != r),
                    min(len(a), len(b)),
                )
                mismatch = (offset + i) // 4
            left.update(a)
            right.update(b)
            offset += len(a)
        if offset == 0 or offset != wav.getnframes() * 4:
            raise ValueError("empty or incomplete reference PCM")
        return {
            "rate": rate,
            "frames": offset // 4,
            "reference_sha256": left.hexdigest(),
            "openbof_sha256": right.hexdigest(),
            "first_different_frame": mismatch,
        }


def _validate_audio_args(args: argparse.Namespace) -> None:
    if (
        sys.byteorder != "little"
        or not args.openbof_script
        or not args.reference_frames
    ):
        raise ValueError(
            "audio comparison requires a little-endian host, timed script and reference frame count"
        )
    if any((args.out / name).exists() for name in ("reference.wav", "openbof.pcm")):
        raise ValueError("use a new output directory for audio comparison")


def _collect_runner_outputs(
    summary: dict[str, Any], failures: list[dict[str, Any]]
) -> dict[str, set[Path]]:
    produced: dict[str, set[Path]] = {}
    for name in ("reference", "openbof"):
        if name not in summary:
            continue
        run = summary[name]
        if run["returncode"]:
            failures.append({"runner": name, "returncode": run["returncode"]})
        for shot in run["missing_shots"]:
            failures.append(
                {"runner": name, "shot": shot, "error": "missing or stale PNG"}
            )
        produced[name] = {Path(p).resolve() for p in run["shots"]}
    return produced


def _check_openbof_frames(
    run: dict[str, Any], differential: bool, failures: list[dict[str, Any]]
) -> None:
    for err in run.get("frame_errors", []):
        failures.append({"error": "FRAME parse error", "detail": err})
    if (
        run["frame_count"] != run["command_count"]
        or len(run["timeline"]) != run["frame_count"]
        or (differential and not run["frame_count"])
    ):
        failures.append(
            {
                "error": "FRAME count mismatch",
                "expected": run["command_count"],
                "actual": run["frame_count"],
            }
        )


def _check_audio_output(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    rates = {
        int(cp["sample_rate"]) for cp in summary["openbof"]["checkpoints"].values()
    }
    if len(rates) != 1:
        raise ValueError("expected one sample rate across audio checkpoints")
    audio = summary["audio"] = compare_audio(args.out, rates.pop())
    if audio["first_different_frame"] is not None:
        failures.append(
            {"error": "source PCM differs", "frame": audio["first_different_frame"]}
        )


def run_checks(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    if args.capture_audio:
        _validate_audio_args(args)
    if (
        args.reference_route is not None
        or args.reference_shots is not None
        or args.reference_frames is not None
    ):
        if args.reference_bin is None:
            raise ValueError(
                "--reference-bin is required when running reference route/shots/frames"
            )
        summary["reference"] = run_reference(
            args.reference_bin,
            args.disc,
            args.out / "reference",
            args.reference_route,
            args.reference_shots,
            args.reference_frames,
            args.out / "reference.wav" if args.capture_audio else None,
        )
    if args.openbof_script is not None:
        summary["openbof"] = run_openbof(
            args.openbof_bin,
            args.disc,
            args.out / "openbof",
            args.openbof_script,
            args.openbof_adapter,
            args.out / "openbof.pcm" if args.capture_audio else None,
            args.capture_only,
        )

    produced = _collect_runner_outputs(summary, failures)
    differential = len(produced) == 2
    if "openbof" in produced:
        _check_openbof_frames(summary["openbof"], differential, failures)

    compare_captures(args, summary, failures, produced)
    if args.capture_audio:
        _check_audio_output(args, summary, failures)
    if args.checkpoints is not None:
        expected = json.loads(args.checkpoints.read_text(encoding="utf-8"))
        actual = summary.get("openbof", {}).get("checkpoints", {})
        cp_failures = check_checkpoints(actual, expected)
        summary["checkpoint_failures"] = cp_failures
        failures.extend(cp_failures)


def _resolve_capture_pairs(
    args: argparse.Namespace,
    summary: dict[str, Any],
    produced: dict[str, set[Path]],
    differential: bool,
) -> list[tuple[str, Path, Path]]:
    pairs: list[tuple[str, Path, Path]] = []
    if args.pairs:
        for spec in args.pairs:
            name, paths = spec.split("=", 1)
            ref_str, ob_str = paths.split(":", 1)
            pairs.append((name, Path(ref_str), Path(ob_str)))
        return pairs
    if differential:
        labels = summary["reference"]["shot_labels"]
        reference = {p.stem: p for p in produced["reference"]}
        for ob in sorted(produced["openbof"]):
            stem = labels.get(ob.stem, ob.stem)
            if stem in reference:
                pairs.append((ob.stem, reference[stem], ob))
    return pairs


def _compare_single_pair(
    name: str,
    left: Path,
    right: Path,
    args: argparse.Namespace,
    summary: dict[str, Any],
    failures: list[dict[str, Any]],
    differential: bool,
) -> None:
    try:
        result = compare_pngs(left, right, args.out / "compare" / f"{name}.png")
    except (OSError, ValueError, struct.error, zlib.error) as error:
        failures.append({"shot": name, "error": str(error)})
        return
    if differential:
        expected = summary["reference"]["ticks"].get(left.stem)
        actual = summary["openbof"]["checkpoints"].get(right.stem, {}).get("ticks")
        result.update(reference_tick=expected, openbof_tick=actual)
        if expected is None or actual != str(expected):
            failures.append(
                {"shot": name, "error": "capture tick missing or different"}
            )
    summary["comparisons"].append(result)
    if not result["identical"]:
        failures.append({"shot": name, "error": "PNG pixels or dimensions differ"})


def compare_captures(
    args: argparse.Namespace,
    summary: dict[str, Any],
    failures: list[dict[str, Any]],
    produced: dict[str, set[Path]],
) -> None:
    """Only explicit standalone pairs can supply files from outside this run."""
    differential = len(produced) == 2
    pairs = _resolve_capture_pairs(args, summary, produced, differential)
    if not pairs and (differential or not produced):
        failures.append({"error": "no PNG pairs"})
    unmatched = {key: paths.copy() for key, paths in produced.items()}
    for name, left, right in pairs:
        if not name or Path(name).name != name:
            raise ValueError(f"invalid pair name: {name}")
        files = {"reference": left.resolve(), "openbof": right.resolve()}
        if any(files[key] not in paths for key, paths in produced.items()):
            failures.append({"shot": name, "error": "PNG not produced by this run"})
            continue
        for key, paths in unmatched.items():
            paths.discard(files[key])
        _compare_single_pair(name, left, right, args, summary, failures, differential)
    if differential:
        for runner, paths in unmatched.items():
            for path in sorted(paths):
                failures.append(
                    {"runner": runner, "shot": str(path), "error": "unmatched PNG"}
                )
