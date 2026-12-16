#!/usr/bin/env python3
"""Differential parity harness comparing openbof against bof3-enhanced."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import wave
import zlib
from pathlib import Path
from typing import Any, NamedTuple


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def decode_png_rgba(path: Path) -> tuple[int, int, bytes]:
    """Decode an 8-bit RGB or RGBA PNG into packed RGBA8 bytes."""
    data = path.read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"not a PNG file: {path}")
    width, height, depth, color_type = struct.unpack_from(">IIBB", data, 16)
    if depth != 8 or color_type not in (2, 6):
        raise ValueError(
            f"unsupported PNG format ({depth}-bit type {color_type}): {path}"
        )
    bpp = 4 if color_type == 6 else 3
    compressed = bytearray()
    pos = 8
    while pos < len(data):
        size, chunk = struct.unpack_from(">I4s", data, pos)
        if chunk == b"IDAT":
            compressed.extend(data[pos + 8 : pos + 8 + size])
        pos += size + 12
    raw = zlib.decompress(compressed)
    stride = width * bpp
    if len(raw) != height * (1 + stride):
        raise ValueError(f"corrupt PNG scanlines: {path}")

    out = bytearray(width * height * 4)
    prev = bytearray(stride)
    for y in range(height):
        row_start = y * (1 + stride)
        flt = raw[row_start]
        cur = bytearray(raw[row_start + 1 : row_start + 1 + stride])
        if flt == 1:
            for i in range(bpp, stride):
                cur[i] = (cur[i] + cur[i - bpp]) & 0xFF
        elif flt == 2:
            for i in range(stride):
                cur[i] = (cur[i] + prev[i]) & 0xFF
        elif flt == 3:
            for i in range(stride):
                left = cur[i - bpp] if i >= bpp else 0
                cur[i] = (cur[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif flt == 4:
            for i in range(stride):
                left = cur[i - bpp] if i >= bpp else 0
                up = prev[i]
                up_left = prev[i - bpp] if i >= bpp else 0
                cur[i] = (cur[i] + _paeth_predictor(left, up, up_left)) & 0xFF
        elif flt != 0:
            raise ValueError(f"unsupported PNG filter {flt}: {path}")
        prev = cur
        dst = y * width * 4
        if bpp == 4:
            out[dst : dst + width * 4] = cur
        else:
            for x in range(width):
                s = x * 3
                d = dst + x * 4
                out[d] = cur[s]
                out[d + 1] = cur[s + 1]
                out[d + 2] = cur[s + 2]
                out[d + 3] = 255
    return width, height, bytes(out)


def encode_png_rgba(path: Path, width: int, height: int, rgba: bytes) -> None:
    """Write packed RGBA8 bytes to an 8-bit RGBA PNG file."""

    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
        return (
            struct.pack(">I4s", len(payload), kind) + payload + struct.pack(">I", crc)
        )

    stride = width * 4
    scanlines = bytearray()
    for y in range(height):
        scanlines.append(0)
        scanlines.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(scanlines), level=6)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", idat)
        + chunk(b"IEND", b"")
    )


def resize_nearest(
    width: int, height: int, rgba: bytes, dst_w: int, dst_h: int
) -> bytes:
    """Nearest-neighbor resize of packed RGBA8 pixels."""
    if width == dst_w and height == dst_h:
        return rgba
    out = bytearray(dst_w * dst_h * 4)
    for dy in range(dst_h):
        sy = (dy * height) // dst_h
        srow = sy * width * 4
        drow = dy * dst_w * 4
        for dx in range(dst_w):
            sx = (dx * width) // dst_w
            s = srow + sx * 4
            d = drow + dx * 4
            out[d : d + 4] = rgba[s : s + 4]
    return bytes(out)


def compare_pngs(
    enhanced_path: Path,
    openbof_path: Path,
    side_by_side_path: Path,
    cmp_w: int = 320,
    cmp_h: int = 240,
) -> dict[str, Any]:
    """Compare two PNGs on a common grid and write a left/right comparison PNG."""
    ew, eh, ergba = decode_png_rgba(enhanced_path)
    ow, oh, orgba = decode_png_rgba(openbof_path)
    er = resize_nearest(ew, eh, ergba, cmp_w, cmp_h)
    orr = resize_nearest(ow, oh, orgba, cmp_w, cmp_h)

    total_diff = 0
    over_thresh = 0
    pixels = cmp_w * cmp_h
    for i in range(0, pixels * 4, 4):
        dr = abs(er[i] - orr[i])
        dg = abs(er[i + 1] - orr[i + 1])
        db = abs(er[i + 2] - orr[i + 2])
        total_diff += dr + dg + db
        if max(dr, dg, db) > 16:
            over_thresh += 1

    combined = bytearray(cmp_w * 2 * cmp_h * 4)
    row_bytes = cmp_w * 4
    for y in range(cmp_h):
        src = y * row_bytes
        dst = y * row_bytes * 2
        combined[dst : dst + row_bytes] = er[src : src + row_bytes]
        combined[dst + row_bytes : dst + row_bytes * 2] = orr[src : src + row_bytes]
    encode_png_rgba(side_by_side_path, cmp_w * 2, cmp_h, bytes(combined))

    return {
        "enhanced": str(enhanced_path),
        "openbof": str(openbof_path),
        "compare_png": str(side_by_side_path),
        "enhanced_size": [ew, eh],
        "openbof_size": [ow, oh],
        # The reduced grid is for inspection only. A single source pixel matters.
        "identical": (ew, eh, ergba) == (ow, oh, orgba),
        "mean_abs_rgb_diff": round(total_diff / (pixels * 3), 3),
        "pixels_diff_gt16_ratio": round(over_thresh / pixels, 4),
    }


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


class Route(NamedTuple):
    flat: str
    flags: list[str]
    shots: dict[str, str]


def expand_enhanced_route(route_path: Path) -> Route:
    """Track the VBlank positions used by Enhanced's tools/route.py without importing it."""
    raw = route_path.read_text(encoding="utf-8")
    if raw.startswith("# bof3-replay-v1 "):
        # Enhanced verifies the exact rules header and indexes absolute holds.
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
            if not words:
                continue
            statement = words
            if words[0] == "at" and len(words) >= 3 and words[1].isdigit():
                anchor, offset = "", int(words[1])
                statement = words[2:]
            verb, *args = statement
            if verb == "require":
                if not args or set(args) - {"fast-cd-load", "fast-story"}:
                    raise ValueError(f"{where}: invalid requirement {args}")
                flags.extend(f"--{arg}" for arg in args)
            elif verb == "shot":
                name = " ".join(args)
                if not re.fullmatch("[a-z0-9_]+", name) or name in shots:
                    raise ValueError(f"{where}: invalid or duplicate shot {name!r}")
                if offset is None:
                    raise ValueError(f"{where}: shot {name} has no known VBlank")
                shots[name] = f"{anchor}+{offset}" if anchor else str(offset)
            elif verb not in ("expect", "compare", "digest"):
                # The binary validates input verbs, including new ones.
                lines[-1] = " ".join(words)
                try:
                    anchor, offset = advance_position(verb, args, anchor, offset)
                except (ValueError, IndexError) as error:
                    raise ValueError(f"{where}: invalid input {raw}") from error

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


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Differential parity harness for openbof vs bof3-enhanced."
    )
    parser.add_argument(
        "--disc", type=Path, default=Path(os.environ.get("BOF3_DISC", ""))
    )
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument(
        "--openbof-bin", type=Path, default=Path("build/linux-sdl-gpu/bin/openbof")
    )
    parser.add_argument(
        "--enhanced-bin",
        type=Path,
        default=Path(__file__).resolve().parents[2]
        / "enhanced/build/linux-x64/bof3-enhanced",
    )
    parser.add_argument("--openbof-script", type=Path)
    parser.add_argument("--openbof-adapter", type=Path)
    parser.add_argument("--enhanced-route", type=Path)
    parser.add_argument("--enhanced-shots", type=str)
    parser.add_argument("--enhanced-frames", type=int)
    parser.add_argument(
        "--pairs", action="append", default=[], help="name=enhanced_png:openbof_png"
    )
    parser.add_argument("--checkpoints", type=Path)
    parser.add_argument(
        "--capture-audio",
        action="store_true",
        help="Record source PCM for a fresh replay directory.",
    )
    parser.add_argument("--capture-only", action="store_true")
    parser.add_argument("--strict", action="store_true")
    return parser.parse_args(argv)


def compare_audio(directory: Path, rate: int) -> dict[str, Any]:
    """Compare pre-device stereo samples, including silence, length and stereo order."""
    left, right = hashlib.sha256(), hashlib.sha256()
    offset = 0
    mismatch = None
    with (
        wave.open(str(directory / "enhanced.wav"), "rb") as wav,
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
            "enhanced_sha256": left.hexdigest(),
            "openbof_sha256": right.hexdigest(),
            "first_different_frame": mismatch,
        }


def run_checks(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    if args.capture_audio:
        if (
            sys.byteorder != "little"
            or not args.openbof_script
            or not args.enhanced_frames
        ):
            raise ValueError(
                "audio comparison requires a little-endian host, timed script and reference frame count"
            )
        if any((args.out / name).exists() for name in ("enhanced.wav", "openbof.pcm")):
            raise ValueError("use a new output directory for audio comparison")
    if (
        args.enhanced_route is not None
        or args.enhanced_shots is not None
        or args.enhanced_frames is not None
    ):
        summary["enhanced"] = run_enhanced(
            args.enhanced_bin,
            args.disc,
            args.out / "enhanced",
            args.enhanced_route,
            args.enhanced_shots,
            args.enhanced_frames,
            args.out / "enhanced.wav" if args.capture_audio else None,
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

    produced = {}
    for name in ("enhanced", "openbof"):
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

    differential = len(produced) == 2
    if "openbof" in produced:
        run = summary["openbof"]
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

    compare_captures(args, summary, failures, produced)
    if args.capture_audio:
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
    if args.checkpoints is not None:
        expected = json.loads(args.checkpoints.read_text(encoding="utf-8"))
        actual = summary.get("openbof", {}).get("checkpoints", {})
        cp_failures = check_checkpoints(actual, expected)
        summary["checkpoint_failures"] = cp_failures
        failures.extend(cp_failures)


def compare_captures(
    args: argparse.Namespace,
    summary: dict[str, Any],
    failures: list[dict[str, Any]],
    produced: dict[str, set[Path]],
) -> None:
    """Only explicit standalone pairs can supply files from outside this run."""
    differential = len(produced) == 2
    pairs: list[tuple[str, Path, Path]] = []
    if args.pairs:
        for spec in args.pairs:
            name, paths = spec.split("=", 1)
            enh_str, ob_str = paths.split(":", 1)
            pairs.append((name, Path(enh_str), Path(ob_str)))
    elif differential:
        labels = summary["enhanced"]["shot_labels"]
        enhanced = {p.stem: p for p in produced["enhanced"]}
        for ob in sorted(produced["openbof"]):
            stem = labels.get(ob.stem, ob.stem)
            if stem in enhanced:
                pairs.append((ob.stem, enhanced[stem], ob))

    if not pairs and (differential or not produced):
        failures.append({"error": "no PNG pairs"})
    unmatched = {key: paths.copy() for key, paths in produced.items()}
    for name, left, right in pairs:
        if not name or Path(name).name != name:
            raise ValueError(f"invalid pair name: {name}")
        files = {"enhanced": left.resolve(), "openbof": right.resolve()}
        if any(files[key] not in paths for key, paths in produced.items()):
            failures.append({"shot": name, "error": "PNG not produced by this run"})
            continue
        for key, paths in unmatched.items():
            paths.discard(files[key])
        try:
            result = compare_pngs(left, right, args.out / "compare" / f"{name}.png")
        except (OSError, ValueError, struct.error, zlib.error) as error:
            failures.append({"shot": name, "error": str(error)})
            continue
        if differential:
            expected = summary["enhanced"]["ticks"].get(left.stem)
            actual = summary["openbof"]["checkpoints"].get(right.stem, {}).get("ticks")
            result.update(enhanced_tick=expected, openbof_tick=actual)
            if expected is None or actual != str(expected):
                failures.append(
                    {"shot": name, "error": "capture tick missing or different"}
                )
        summary["comparisons"].append(result)
        if not result["identical"]:
            failures.append({"shot": name, "error": "PNG pixels or dimensions differ"})
    if differential:
        for runner, paths in unmatched.items():
            for path in sorted(paths):
                failures.append(
                    {"runner": runner, "shot": str(path), "error": "unmatched PNG"}
                )


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    failures: list[dict[str, Any]] = []
    summary: dict[str, Any] = {
        "disc": str(args.disc),
        "comparisons": [],
        "failures": failures,
    }
    try:
        run_checks(args, summary, failures)
    except (OSError, ValueError, KeyError, wave.Error, EOFError) as error:
        failures.append({"error": str(error)})
    summary["ok"] = not failures
    summary_path = args.out / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        f"Wrote {summary_path} (ok={summary['ok']}, pairs={len(summary['comparisons'])}, failures={len(failures)})"
    )
    if args.strict and failures:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
