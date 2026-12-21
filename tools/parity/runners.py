"""Subprocess runners for the Enhanced and OpenBOF executables."""

import json
import os
import subprocess
from pathlib import Path
from typing import Any

from .route import artifacts, expand_enhanced_route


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


def run_enhanced(
    enhanced_bin: Path,
    disc: Path,
    out_dir: Path,
    route: Path | None,
    shots_override: str | None,
    frames: int | None,
    audio: Path | None = None,
) -> dict[str, Any]:
    """Execute bof3-enhanced --vanilla --offscreen --unthrottled and return run metadata."""
    out_dir.mkdir(parents=True, exist_ok=True)
    report_path = out_dir / "report.json"
    before = artifacts(out_dir)
    args = [
        str(enhanced_bin),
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
        expanded = expand_enhanced_route(route)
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

    proc = subprocess.run(
        args, env=headless_env(), capture_output=True, text=True, check=False
    )
    fresh = {p for p, *_ in artifacts(out_dir) - before}
    shots = {p for p in fresh if p.suffix == ".png"}
    # Enhanced names files after the resolved VBlank, not the route label.
    by_anchor = {}
    ticks = {}
    if report_path in fresh:
        report = json.loads(report_path.read_text(encoding="utf-8"))
        for shot in report["artifacts"]["shots"]:
            path = out_dir / Path(shot["path"]).name
            if path in shots:
                by_anchor[shot["at"]] = path.stem
                ticks[path.stem] = shot["vblank"]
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

    proc = subprocess.run(
        args,
        input="".join(f"{line}\n" for line in stdin_lines),
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    checkpoints = {}
    timeline = []
    frame_errors = []
    expected_tick = 0
    for line in proc.stdout.splitlines():
        if line != "FRAME" and not line.startswith("FRAME "):
            continue
        index = len(timeline)
        try:
            fields = {}
            for token in line.split()[1:]:
                key, sep, value = token.partition("=")
                if not sep or not key or key in fields:
                    raise ValueError(f"malformed or duplicate field {token!r}")
                fields[key] = value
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
        except (KeyError, ValueError) as error:
            frame_errors.append(f"command {index + 1}: {error}")
            break
        timeline.append([tick, fields.get("area", ""), stubs])
        if shot:
            checkpoints[shot] = fields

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
