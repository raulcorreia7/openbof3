"""Subprocess runners for the external reference executable, bof3-decomp, and OpenBOF."""

import json
import os
import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from .route import artifacts, expand_reference_route

PINNED_DECOMP_REVISION = "9a2fafd90525"
DEFAULT_DECOMP_BUILD_FLAGS: tuple[str, ...] = ("MATCHING=0", "NATIVE=1")
DEFAULT_DECOMP_HOOKS: tuple[str, ...] = (
    "oracle_trace",
    "rng_audit",
    "scene_transition",
    "save_slot",
)
ACT1_VERTICAL_SLICE_STAGES: tuple[str, ...] = (
    "boot",
    "dauna",
    "battle",
    "world_map",
    "cedar_woods",
)
SAVE_LOAD_CONTINUITY_STAGES: tuple[str, ...] = ("save", "load", "resume")
PARITY_SCENARIOS: dict[str, dict[str, Any]] = {
    "act1_vertical_slice": {
        "description": "Act 1 vertical slice: Boot -> Dauna -> Battle -> World Map -> Cedar Woods",
        "stages": ACT1_VERTICAL_SLICE_STAGES,
    },
    "save_load_resume": {
        "description": "Save, load, and resume continuity across memory card serialization",
        "stages": SAVE_LOAD_CONTINUITY_STAGES,
    },
}


@dataclass(frozen=True)
class DecompReferenceConfig:
    """Configuration for running or consuming the isolated bof3-decomp reference driver."""

    driver_bin: Path | None = None
    repo_dir: Path | None = None
    pinned_revision: str = PINNED_DECOMP_REVISION
    build_flags: tuple[str, ...] = DEFAULT_DECOMP_BUILD_FLAGS
    hooks: tuple[str, ...] = DEFAULT_DECOMP_HOOKS
    data_path: Path | None = None
    input_sequence: Path | None = None
    scenario: str = "act1_vertical_slice"
    seed: int = 0
    frames: int | None = None
    captured_trace: Path | None = None


def _split_csv_env(name: str, default: tuple[str, ...]) -> tuple[str, ...]:
    raw = os.environ.get(name, "").strip()
    if not raw:
        return default
    parts = tuple(item.strip() for item in raw.split(",") if item.strip())
    return parts or default


def _optional_path_from_env(*names: str) -> Path | None:
    for name in names:
        raw = os.environ.get(name, "").strip()
        if raw:
            return Path(raw)
    return None


def resolve_decomp_reference_config(
    *,
    driver_bin: Path | None = None,
    repo_dir: Path | None = None,
    pinned_revision: str | None = None,
    build_flags: list[str] | tuple[str, ...] | None = None,
    hooks: list[str] | tuple[str, ...] | None = None,
    data_path: Path | None = None,
    input_sequence: Path | None = None,
    scenario: str = "act1_vertical_slice",
    seed: int = 0,
    frames: int | None = None,
    captured_trace: Path | None = None,
) -> DecompReferenceConfig:
    """Resolve isolated bof3-decomp reference settings from CLI arguments or environment."""
    resolved_bin = driver_bin or _optional_path_from_env("BOF3_DECOMP_REF_BIN")
    resolved_repo = repo_dir or _optional_path_from_env("BOF3_DECOMP_REF_REPO")
    resolved_rev = (
        pinned_revision
        or os.environ.get("BOF3_DECOMP_REV", "").strip()
        or PINNED_DECOMP_REVISION
    )
    resolved_flags = (
        tuple(flag.strip() for flag in build_flags if flag.strip())
        if build_flags
        else _split_csv_env("BOF3_DECOMP_BUILD_FLAGS", DEFAULT_DECOMP_BUILD_FLAGS)
    )
    resolved_hooks = (
        tuple(hook.strip() for hook in hooks if hook.strip())
        if hooks
        else _split_csv_env("BOF3_DECOMP_HOOKS", DEFAULT_DECOMP_HOOKS)
    )
    resolved_data = data_path or _optional_path_from_env(
        "BOF3_DECOMP_DATA", "BOF3_DISC"
    )
    if resolved_data is not None and not str(resolved_data):
        resolved_data = None
    resolved_input = input_sequence or _optional_path_from_env("BOF3_DECOMP_INPUT")
    resolved_trace = captured_trace or _optional_path_from_env("BOF3_DECOMP_TRACE")
    return DecompReferenceConfig(
        driver_bin=resolved_bin,
        repo_dir=resolved_repo,
        pinned_revision=resolved_rev,
        build_flags=resolved_flags,
        hooks=resolved_hooks,
        data_path=resolved_data,
        input_sequence=resolved_input,
        scenario=scenario,
        seed=seed,
        frames=frames,
        captured_trace=resolved_trace,
    )


def verify_decomp_revision(
    repo_dir: Path, pinned_revision: str = PINNED_DECOMP_REVISION
) -> tuple[bool, str]:
    """Verify an isolated bof3-decomp checkout matches the pinned git revision."""
    if not repo_dir.is_dir():
        return False, f"bof3-decomp repo directory not found: {repo_dir}"
    proc = subprocess.run(
        ["git", "-C", str(repo_dir), "rev-parse", "HEAD"],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        detail = proc.stderr.strip() or f"git exited {proc.returncode}"
        return False, f"failed to inspect bof3-decomp revision: {detail}"
    head = proc.stdout.strip()
    if not head.lower().startswith(pinned_revision.lower()):
        return (
            False,
            f"bof3-decomp revision mismatch: expected {pinned_revision}, got {head}",
        )
    return True, head


def _build_decomp_driver_args(
    config: DecompReferenceConfig, trace_out: Path
) -> list[str]:
    assert config.driver_bin is not None
    args = [
        str(config.driver_bin),
        "--revision",
        config.pinned_revision,
        "--scenario",
        config.scenario,
        "--seed",
        str(config.seed),
        "--oracle-trace",
        str(trace_out),
    ]
    if config.data_path is not None:
        args.extend(["--data", str(config.data_path)])
    if config.input_sequence is not None:
        args.extend(["--input", str(config.input_sequence)])
    if config.frames is not None:
        args.extend(["--frames", str(config.frames)])
    for hook in config.hooks:
        args.extend(["--hook", hook])
    for flag in config.build_flags:
        args.extend(["--build-flag", flag])
    return args


def _decomp_provenance(
    config: DecompReferenceConfig,
    *,
    mode: str,
    resolved_revision: str,
    trace_path: Path,
) -> dict[str, Any]:
    return {
        "runner": "bof3-decomp",
        "mode": mode,
        "revision": resolved_revision,
        "pinned_revision": config.pinned_revision,
        "build_flags": list(config.build_flags),
        "hooks": list(config.hooks),
        "scenario": config.scenario,
        "seed": config.seed,
        "trace_path": str(trace_path.resolve()),
    }


def _skip_decomp_reference(
    config: DecompReferenceConfig, reason: str
) -> dict[str, Any]:
    return {
        "status": "SKIPPED",
        "ok": False,
        "skipped": True,
        "mode": "unavailable",
        "pinned_revision": config.pinned_revision,
        "scenario": config.scenario,
        "reason": reason,
        "trace_path": None,
        "provenance": None,
    }


def _fail_decomp_reference(
    config: DecompReferenceConfig,
    reason: str,
    *,
    mode: str = "live",
    returncode: int | None = None,
    stderr_tail: list[str] | None = None,
) -> dict[str, Any]:
    result: dict[str, Any] = {
        "status": "FAIL",
        "ok": False,
        "skipped": False,
        "mode": mode,
        "pinned_revision": config.pinned_revision,
        "scenario": config.scenario,
        "reason": reason,
        "trace_path": None,
        "provenance": None,
    }
    if returncode is not None:
        result["returncode"] = returncode
    if stderr_tail is not None:
        result["stderr_tail"] = stderr_tail
    return result


def run_decomp_reference(
    config: DecompReferenceConfig, out_dir: Path
) -> dict[str, Any]:
    """Run the isolated bof3-decomp native driver or load an independently captured trace.

    Unavailable reference binaries or data are returned explicitly as ``SKIPPED`` and never
    as a silent pass.
    """
    if not config.pinned_revision.strip():
        return _fail_decomp_reference(config, "pinned bof3-decomp revision is empty")

    resolved_revision = config.pinned_revision
    if config.repo_dir is not None:
        rev_ok, rev_detail = verify_decomp_revision(
            config.repo_dir, config.pinned_revision
        )
        if not rev_ok:
            return _fail_decomp_reference(config, rev_detail)
        resolved_revision = rev_detail

    if config.driver_bin is not None:
        if not config.driver_bin.is_file():
            return _skip_decomp_reference(
                config,
                f"bof3-decomp reference driver not found at {config.driver_bin}; "
                f"set --decomp-reference-bin / BOF3_DECOMP_REF_BIN (pinned {config.pinned_revision}) "
                "or provide --reference-oracle-trace",
            )
        if config.data_path is not None and not config.data_path.exists():
            return _skip_decomp_reference(
                config,
                f"bof3-decomp reference data unavailable at {config.data_path}",
            )
        if config.input_sequence is not None and not config.input_sequence.is_file():
            return _fail_decomp_reference(
                config,
                f"reference input sequence not found: {config.input_sequence}",
            )
        out_dir.mkdir(parents=True, exist_ok=True)
        trace_out = out_dir / "reference_oracle.jsonl"
        if trace_out.exists():
            trace_out.unlink()
        env = headless_env()
        env.update(
            BOF3_DECOMP_REV=config.pinned_revision,
            BOF3_DECOMP_BUILD_FLAGS=",".join(config.build_flags),
            BOF3_DECOMP_HOOKS=",".join(config.hooks),
            BOF3_DECOMP_SCENARIO=config.scenario,
        )
        args = _build_decomp_driver_args(config, trace_out)
        proc = subprocess.run(
            args, env=env, capture_output=True, text=True, check=False
        )
        stderr_tail = proc.stderr.splitlines()[-10:]
        if proc.returncode != 0:
            return _fail_decomp_reference(
                config,
                f"bof3-decomp reference driver exited with code {proc.returncode}",
                returncode=proc.returncode,
                stderr_tail=stderr_tail,
            )
        if not trace_out.is_file() or trace_out.stat().st_size == 0:
            return _fail_decomp_reference(
                config,
                "bof3-decomp reference driver produced an empty or missing oracle trace",
                returncode=proc.returncode,
                stderr_tail=stderr_tail,
            )
        provenance = _decomp_provenance(
            config,
            mode="live",
            resolved_revision=resolved_revision,
            trace_path=trace_out,
        )
        return {
            "status": "OK",
            "ok": True,
            "skipped": False,
            "mode": "live",
            "returncode": proc.returncode,
            "pinned_revision": config.pinned_revision,
            "resolved_revision": resolved_revision,
            "scenario": config.scenario,
            "trace_path": str(trace_out.resolve()),
            "provenance": provenance,
            "stderr_tail": stderr_tail,
        }

    if config.captured_trace is not None:
        if not config.captured_trace.is_file():
            return _skip_decomp_reference(
                config,
                f"captured reference oracle trace unavailable at {config.captured_trace}",
            )
        if config.captured_trace.stat().st_size == 0:
            return _fail_decomp_reference(
                config,
                f"captured reference oracle trace is empty: {config.captured_trace}",
                mode="captured_trace",
            )
        provenance = _decomp_provenance(
            config,
            mode="captured_trace",
            resolved_revision=resolved_revision,
            trace_path=config.captured_trace,
        )
        return {
            "status": "OK",
            "ok": True,
            "skipped": False,
            "mode": "captured_trace",
            "pinned_revision": config.pinned_revision,
            "resolved_revision": resolved_revision,
            "scenario": config.scenario,
            "trace_path": str(config.captured_trace.resolve()),
            "provenance": provenance,
        }

    return _skip_decomp_reference(
        config,
        f"bof3-decomp@{config.pinned_revision} reference coverage unavailable: "
        "provide --decomp-reference-bin (or BOF3_DECOMP_REF_BIN) or --reference-oracle-trace",
    )


def headless_env() -> dict[str, str]:
    """Isolated headless environment matching the repo's offscreen test discipline."""
    env = dict(os.environ)
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    env.update(
        SDL_VIDEODRIVER="offscreen",
        SDL_VIDEO_DRIVER="offscreen",
        SDL_AUDIO_DRIVER="dummy",
        SDL_AUDIODRIVER="dummy",
        PULSE_SERVER="/dev/null",
        PIPEWIRE_REMOTE="/dev/null",
    )
    return env


def _build_reference_args(
    reference_bin: Path,
    disc: Path,
    out_dir: Path,
    report_path: Path,
    route: Path | None,
    shots_override: str | None,
    frames: int | None,
    audio: Path | None,
) -> tuple[list[str], dict[str, str], list[str]]:
    args = [
        str(reference_bin),
        "--vanilla",
        "--offscreen",
        "--unthrottled",
        "--mute-audio",
        "--out",
        str(out_dir),
        "--report",
        str(report_path),
        "--crash-dir",
        str(out_dir / "crashes"),
    ]
    labels: dict[str, str] = {}
    if route is not None:
        expanded = expand_reference_route(route)
        labels = expanded.shots
        raw_input = out_dir / "route_raw.txt"
        raw_input.write_text(expanded.flat, encoding="utf-8")
        args.extend([*expanded.flags, "--input", str(raw_input)])
    anchors = list(dict.fromkeys(labels.values()))
    if shots_override is not None:
        anchors = [s.strip() for s in shots_override.split(",") if s.strip()]
    if anchors:
        args.extend(["--shot", ",".join(anchors)])
    if frames is not None:
        args.extend(["--frames", str(frames)])
    if audio is not None:
        args.extend(["--audio-out", str(audio)])
    args.append(str(disc))
    return args, labels, anchors


def _collect_reference_shots(
    report_path: Path, out_dir: Path, fresh: set[Path], shots: set[Path]
) -> tuple[dict[str, str], dict[str, Any]]:
    by_anchor: dict[str, str] = {}
    ticks: dict[str, Any] = {}
    if report_path not in fresh:
        return by_anchor, ticks
    report = json.loads(report_path.read_text(encoding="utf-8"))
    for shot in report["artifacts"]["shots"]:
        path = out_dir / Path(shot["path"]).name
        if path in shots:
            by_anchor[shot["at"]] = path.stem
            ticks[path.stem] = shot["vblank"]
    return by_anchor, ticks


def run_reference(
    reference_bin: Path,
    disc: Path,
    out_dir: Path,
    route: Path | None,
    shots_override: str | None,
    frames: int | None,
    audio: Path | None = None,
) -> dict[str, Any]:
    """Execute an external reference executable offscreen and return run metadata."""
    out_dir.mkdir(parents=True, exist_ok=True)
    report_path = out_dir / "report.json"
    before = artifacts(out_dir)
    args, labels, anchors = _build_reference_args(
        reference_bin, disc, out_dir, report_path, route, shots_override, frames, audio
    )
    proc = subprocess.run(
        args, env=headless_env(), capture_output=True, text=True, check=False
    )
    fresh = {p for p, *_ in artifacts(out_dir) - before}
    shots = {p for p in fresh if p.suffix == ".png"}
    # The reference runner names files after the resolved VBlank, not the route label.
    by_anchor, ticks = _collect_reference_shots(report_path, out_dir, fresh, shots)
    requested = {s + "+0" if ":" in s and "+" not in s else s for s in anchors}
    return {
        "returncode": proc.returncode,
        "report": str(report_path) if report_path in fresh else None,
        "shots": sorted(map(str, shots)),
        "ticks": ticks,
        "shot_labels": {
            name: by_anchor[at] for name, at in labels.items() if at in by_anchor
        },
        "missing_shots": sorted(requested - by_anchor.keys()),
        "stderr_tail": proc.stderr.splitlines()[-10:],
    }


def _parse_openbof_script(
    script_path: Path, out_dir: Path
) -> tuple[list[str], list[str | None]]:
    stdin_lines: list[str] = []
    shot_names: list[str | None] = []
    for line in script_path.read_text(encoding="utf-8").splitlines():
        stripped = line.split("#", 1)[0].strip()
        if not stripped:
            continue
        parts = stripped.split()
        if len(parts) not in (2, 3):
            raise ValueError(f"invalid openbof script line: {line}")
        key, count = parts[0], parts[1]
        if len(parts) >= 3:
            shot_name = parts[2]
            shot_file = out_dir / (
                shot_name if shot_name.endswith(".png") else f"{shot_name}.png"
            )
            if shot_file.parent != out_dir or shot_file.stem in shot_names:
                raise ValueError(f"invalid or duplicate screenshot: {shot_name}")
            stdin_lines.append(f"{key} {count} {shot_file}")
            shot_names.append(shot_file.stem)
        else:
            stdin_lines.append(f"{key} {count}")
            shot_names.append(None)
    return stdin_lines, shot_names


def _parse_frame_fields(line: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    for token in line.split()[1:]:
        key, sep, value = token.partition("=")
        if not sep or not key or key in fields:
            raise ValueError(f"malformed or duplicate field {token!r}")
        fields[key] = value
    return fields


def _validate_frame_entry(
    fields: dict[str, str],
    index: int,
    timeline: list[list[Any]],
    stdin_lines: list[str],
    shot_names: list[str | None],
    expected_tick: int,
) -> tuple[int, int, str | None]:
    tick = int(fields["ticks"])
    session = fields.get("mode") == "Session"
    stubs = int(fields["stubs"] if session else fields.get("stubs", "0"))
    if tick < 0 or stubs < 0 or (timeline and tick < timeline[-1][0]):
        raise ValueError("invalid tick or stub count")
    if index >= len(stdin_lines):
        raise ValueError("extra FRAME")
    expected_tick += int(stdin_lines[index].split()[1])
    if session and tick != expected_tick:
        raise ValueError(f"expected tick {expected_tick}, got {tick}")
    shot = shot_names[index]
    if "shot" in fields and fields["shot"] != shot:
        raise ValueError(f"unexpected shot {fields['shot']!r}")
    return tick, stubs, shot


def _parse_openbof_frames(
    stdout: str, stdin_lines: list[str], shot_names: list[str | None]
) -> tuple[list[list[Any]], dict[str, dict[str, str]], list[str]]:
    checkpoints: dict[str, dict[str, str]] = {}
    timeline: list[list[Any]] = []
    frame_errors: list[str] = []
    expected_tick = 0
    for line in stdout.splitlines():
        if line != "FRAME" and not line.startswith("FRAME "):
            continue
        index = len(timeline)
        try:
            fields = _parse_frame_fields(line)
            tick, stubs, shot = _validate_frame_entry(
                fields, index, timeline, stdin_lines, shot_names, expected_tick
            )
            expected_tick += int(stdin_lines[index].split()[1])
        except (KeyError, ValueError) as error:
            frame_errors.append(f"command {index + 1}: {error}")
            break
        timeline.append([tick, fields.get("area", ""), stubs])
        if shot:
            checkpoints[shot] = fields
    return timeline, checkpoints, frame_errors


def _build_openbof_args(
    openbof_bin: Path,
    disc: Path,
    profile_dir: Path,
    adapter: Path | None,
    audio: Path | None,
    capture_only: bool,
) -> list[str]:
    args = [
        str(openbof_bin),
        "--vanilla",
        "--offscreen",
        "--mute-audio",
        "--size",
        "1280x960",
        "--profile",
        str(profile_dir),
        "--disc",
        str(disc),
    ]
    if capture_only:
        args.append("--capture-only")
    if audio is not None:
        args.extend(["--pcm-out", str(audio)])
    if adapter is not None:
        args.extend(["--adapter", str(adapter)])
    return args


def run_openbof(
    openbof_bin: Path,
    disc: Path,
    out_dir: Path,
    script_path: Path,
    adapter: Path | None = None,
    audio: Path | None = None,
    capture_only: bool = False,
) -> dict[str, Any]:
    """Execute openbof --vanilla --offscreen --mute-audio and parse FRAME checkpoints."""
    out_dir.mkdir(parents=True, exist_ok=True)
    profile_dir = out_dir / "profile"
    profile_dir.mkdir(parents=True, exist_ok=True)
    before = artifacts(out_dir)
    args = _build_openbof_args(
        openbof_bin, disc, profile_dir, adapter, audio, capture_only
    )
    stdin_lines, shot_names = _parse_openbof_script(script_path, out_dir)
    proc = subprocess.run(
        args,
        input="".join(f"{line}\n" for line in stdin_lines),
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    timeline, checkpoints, frame_errors = _parse_openbof_frames(
        proc.stdout, stdin_lines, shot_names
    )
    shots = {p for p, *_ in artifacts(out_dir) - before if p.suffix == ".png"}
    report = {
        "returncode": proc.returncode,
        "frame_count": len(timeline),
        "timeline": timeline,
        "command_count": len(stdin_lines),
        "checkpoints": checkpoints,
        "frame_errors": frame_errors,
        "shots": sorted(map(str, shots)),
        "missing_shots": sorted({s for s in shot_names if s} - {p.stem for p in shots}),
        "stderr_tail": proc.stderr.splitlines()[-10:],
    }
    (out_dir / "report.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8"
    )
    return report
