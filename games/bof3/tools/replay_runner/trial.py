"""Playback execution and per-trial result collection."""

import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import image_trace

from .model import ROOT
from .recording import check_client_timeline, digest, expected_checkpoints, recording


def play(
    args: argparse.Namespace, case: dict, out: Path, route: Path, inputs: Path
) -> dict:
    reference = out / "reference"
    profile = out / "openbof/profile"
    for start in [reference, profile]:
        folder = start / "saves"
        folder.mkdir(parents=True)
        for port, expected in enumerate(case.get("cards", []), 1):
            card = folder / f"card{port}.mcr"
            shutil.copyfile(args.cards / card.name, card)
            if digest(card) != expected:
                raise ValueError(f"card {port} differs from fixture")
    env = {
        key: value for key, value in os.environ.items() if not key.startswith("BOF3_")
    }
    env["BOF3_SAVE_DIR"] = str(reference / "saves")
    env["SDL_GPU_DRIVER"] = "vulkan"
    if args.trace_build:
        env["BOF3_OVERLAY_TRACE"] = str(out)
        paths = [str(args.trace_build / "openbof"), str(args.build / "lib")]
        if env.get("LD_LIBRARY_PATH"):
            paths.append(env["LD_LIBRARY_PATH"])
        env["LD_LIBRARY_PATH"] = os.pathsep.join(paths)
    for name in (
        "HOME",
        "XDG_CONFIG_HOME",
        "XDG_CACHE_HOME",
        "XDG_DATA_HOME",
        "XDG_STATE_HOME",
    ):
        env[name] = str(out / name)
    checkpoints = out / "expected.json"
    checkpoints.write_text(json.dumps(expected_checkpoints(case)))
    cmd = [
        sys.executable,
        "-B",
        "-m",
        "tools.parity",
        "--strict",
        "--capture-audio",
        "--out",
        out,
        "--disc",
        args.disc,
        "--reference-bin",
        args.reference_bin,
        "--reference-route",
        route,
        "--reference-frames",
        str(case["ticks"]),
        "--openbof-bin",
        args.build / "bin/openbof",
        "--openbof-script",
        inputs,
        "--checkpoints",
        checkpoints,
    ]
    if case.get("through") is not None:
        cmd.extend(
            [
                "--reference-shots",
                ",".join(str(tick) for tick, _ in case["markers"].values()),
            ]
        )
    if args.capture_only:
        cmd.append("--capture-only")
    result = subprocess.run(cmd, env=env, cwd=ROOT, check=False)
    return trial_result(out, case, result.returncode, traced=bool(args.trace_build))


def _check_reference_and_dimensions(
    reference: dict, report: dict, case: dict, returncode: int, failures: list
) -> None:
    if returncode and not failures:
        failures.append({"error": "runner failed"})
    if (
        reference["seed"] != case["soak_seed"]
        or reference["vblanks"] != case["ticks"]
        or reference["stubs"]
        or reference["low_reads"]
        or reference["status"]
    ):
        failures.append({"error": "reference timeline or status changed"})
    if any(
        pair["openbof_size"] != case["dimensions"] for pair in report["comparisons"]
    ):
        failures.append({"error": "wrong capture dimensions"})


def _check_audio_result(report: dict, case: dict, failures: list) -> dict:
    audio = report.get("audio", {})
    expected_pcm = case.get("pcm_sha256")
    if expected_pcm is not None and audio.get("openbof_sha256") != expected_pcm:
        failures.append({"error": "source PCM baseline changed"})
    if (
        audio.get("rate") != case["audio_rate"]
        or not audio.get("frames")
        or audio.get("reference_sha256") != audio.get("openbof_sha256")
        or audio.get("first_different_frame") is not None
    ):
        failures.append({"error": "source PCM differs"})
    return audio


def _record_overlay_trace(out: Path, case: dict, outputs: dict, failures: list) -> None:
    try:
        reference_trace, client_trace = out / "reference.tsv", out / "openbof.tsv"
        if reference_trace.is_symlink() or client_trace.is_symlink():
            raise ValueError("overlay traces must be local")
        if image_trace.compare(reference_trace, client_trace) != case.get("residency"):
            raise ValueError("ordered residency events differ from the recording")
        outputs["reference.tsv"] = outputs["openbof.tsv"] = digest(reference_trace)
    except (ValueError, OSError) as exc:
        failures.append({"error": f"image trace comparison failed: {exc}"})


def _record_card_outputs(
    reference_dir: Path, profile: Path, case: dict, outputs: dict, failures: list
) -> None:
    expected = case.get("final_cards", case.get("cards"))
    for port in (1, 2):
        name = f"card{port}.mcr"
        for owner, folder in (("openbof", profile), ("reference", reference_dir)):
            outputs[f"{owner}/{name}"] = digest(folder / "saves" / name)
        if outputs[f"openbof/{name}"] != outputs[f"reference/{name}"] or (
            expected and outputs[f"openbof/{name}"] != expected[port - 1]
        ):
            failures.append({"error": "unexpected card contents", "card": name})


def trial_result(
    out: Path, case: dict, returncode: int = 0, *, traced: bool = False
) -> dict:
    """Check original artifacts both after capture and during offline review."""
    reference_dir = out / "reference"
    profile = out / "openbof/profile"
    report = json.loads((out / "summary.json").read_text())
    reference = json.loads((reference_dir / "report.json").read_text())
    failures = report["failures"]
    _check_reference_and_dimensions(reference, report, case, returncode, failures)
    audio = _check_audio_result(report, case, failures)
    images = [[event["vblank"], event["image"]] for event in reference["images"]]
    if images != case["images"]:
        failures.append({"error": "reference image timeline differs"})
    observed = report["openbof"]["timeline"]
    failures.extend(check_client_timeline(observed, case))
    outputs = {
        str(p.relative_to(out)): digest(p)
        for base in [reference_dir, out / "openbof"]
        for p in base.glob("*.png")
    }
    if traced:
        _record_overlay_trace(out, case, outputs, failures)
    _record_card_outputs(reference_dir, profile, case, outputs, failures)
    return {
        "timeline": observed,
        "audio": audio,
        "outputs": outputs,
        "checkpoints": report["openbof"]["checkpoints"],
        "reference_images": reference["images"],
        "flat_route": digest(reference_dir / "route_raw.txt"),
        "failures": failures,
    }


def preflight(routes: list[Path], through: str | None = None) -> int:
    if not routes:
        raise ValueError("no recordings found")
    for route in routes:
        case, commands = recording(route, through)
        scope = f" partial through {through}" if through else ""
        print(
            f"{route.name}{scope} {case['ticks']} ticks, {len(commands)} commands, {len(case['markers'])} captures"
        )
    return 0
