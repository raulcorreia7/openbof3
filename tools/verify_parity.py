#!/usr/bin/env python3
"""Differential parity harness comparing openbof against bof3-enhanced."""

from __future__ import annotations

import argparse
import json
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path
from typing import Any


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


def expand_enhanced_route(route_path: Path) -> tuple[list[str], list[str]]:
    """Expand route includes into raw wait/hold/tap/press lines and collect shot specs."""
    raw_lines: list[str] = []
    shots: list[str] = []
    seen: set[Path] = set()

    def walk(path: Path) -> None:
        resolved = path.resolve()
        if resolved in seen:
            return
        seen.add(resolved)
        for line in resolved.read_text(encoding="utf-8").splitlines():
            stripped = line.split("#", 1)[0].strip()
            if not stripped:
                continue
            parts = stripped.split()
            head = parts[0].lower()
            if head == "include" and len(parts) >= 2:
                walk(resolved.parent / parts[1])
            elif head == "shot" and len(parts) >= 2:
                shots.append(parts[1])
            elif head in ("wait", "hold", "tap", "press"):
                raw_lines.append(stripped)

    walk(route_path)
    return raw_lines, shots


def run_enhanced(
    enhanced_bin: Path,
    disc: Path,
    out_dir: Path,
    route: Path | None,
    shots_override: str | None,
    frames: int | None,
) -> dict[str, Any]:
    """Execute bof3-enhanced --vanilla --offscreen --unthrottled and return run metadata."""
    out_dir.mkdir(parents=True, exist_ok=True)
    report_path = out_dir / "report.json"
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
    ]
    collected_shots: list[str] = []
    if route is not None:
        raw_lines, collected_shots = expand_enhanced_route(route)
        raw_input = out_dir / "route_raw.txt"
        raw_input.write_text("\n".join(raw_lines) + "\n", encoding="utf-8")
        args.extend(["--input", str(raw_input)])
    shots_spec = (
        shots_override if shots_override is not None else ",".join(collected_shots)
    )
    if shots_spec:
        args.extend(["--shot", shots_spec])
    if frames is not None:
        args.extend(["--frames", str(frames)])
    args.append(str(disc))

    proc = subprocess.run(
        args, env=headless_env(), capture_output=True, text=True, check=False
    )
    return {
        "returncode": proc.returncode,
        "report": str(report_path) if report_path.is_file() else None,
        "shots": sorted(str(p) for p in out_dir.glob("*.png")),
        "stderr_tail": proc.stderr.splitlines()[-10:],
    }


def run_openbof(
    openbof_bin: Path,
    disc: Path,
    out_dir: Path,
    script_path: Path,
) -> dict[str, Any]:
    """Execute openbof --vanilla --offscreen --mute-audio and parse FRAME checkpoints."""
    out_dir.mkdir(parents=True, exist_ok=True)
    profile_dir = out_dir / "profile"
    profile_dir.mkdir(parents=True, exist_ok=True)
    args = [
        str(openbof_bin),
        "--vanilla",
        "--offscreen",
        "--mute-audio",
        "--profile",
        str(profile_dir),
        "--disc",
        str(disc),
    ]

    stdin_lines: list[str] = []
    shot_names: list[str | None] = []
    for line in script_path.read_text(encoding="utf-8").splitlines():
        stripped = line.split("#", 1)[0].strip()
        if not stripped:
            continue
        parts = stripped.split()
        if len(parts) < 2:
            raise ValueError(f"invalid openbof script line: {line}")
        key, count = parts[0], parts[1]
        if len(parts) >= 3:
            shot_name = parts[2]
            shot_file = out_dir / (
                shot_name if shot_name.endswith(".png") else f"{shot_name}.png"
            )
            stdin_lines.append(f"{key} {count} {shot_file}")
            shot_names.append(shot_file.stem)
        else:
            stdin_lines.append(f"{key} {count}")
            shot_names.append(None)

    proc = subprocess.run(
        args,
        input="\n".join(stdin_lines) + "\n",
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    frames_out: list[dict[str, str]] = []
    checkpoints: dict[str, dict[str, str]] = {}
    for line in proc.stdout.splitlines():
        if line.startswith("FRAME "):
            state = dict(pair.split("=", 1) for pair in line.split()[1:] if "=" in pair)
            idx = len(frames_out)
            frames_out.append(state)
            if idx < len(shot_names) and shot_names[idx] is not None:
                checkpoints[shot_names[idx] or ""] = state

    report = {
        "returncode": proc.returncode,
        "frame_count": len(frames_out),
        "checkpoints": checkpoints,
        "shots": sorted(str(p) for p in out_dir.glob("*.png")),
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
        default=Path(
            "/home/rcorreia/projects/bof3/enhanced/build/linux-x64/bof3-enhanced"
        ),
    )
    parser.add_argument("--openbof-script", type=Path)
    parser.add_argument("--enhanced-route", type=Path)
    parser.add_argument("--enhanced-shots", type=str)
    parser.add_argument("--enhanced-frames", type=int)
    parser.add_argument(
        "--pairs", action="append", default=[], help="name=enhanced_png:openbof_png"
    )
    parser.add_argument("--checkpoints", type=Path)
    parser.add_argument("--strict", action="store_true")
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    summary: dict[str, Any] = {"disc": str(args.disc)}
    failures: list[dict[str, Any]] = []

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
        )
        if summary["enhanced"]["returncode"] != 0:
            failures.append(
                {"runner": "enhanced", "returncode": summary["enhanced"]["returncode"]}
            )

    if args.openbof_script is not None:
        summary["openbof"] = run_openbof(
            args.openbof_bin, args.disc, args.out / "openbof", args.openbof_script
        )
        if summary["openbof"]["returncode"] != 0:
            failures.append(
                {"runner": "openbof", "returncode": summary["openbof"]["returncode"]}
            )

    pair_results: list[dict[str, Any]] = []
    if args.pairs:
        for spec in args.pairs:
            name, paths = spec.split("=", 1)
            enh_str, ob_str = paths.split(":", 1)
            pair_results.append(
                compare_pngs(
                    Path(enh_str), Path(ob_str), args.out / "compare" / f"{name}.png"
                )
            )
    else:
        enh_dir = args.out / "enhanced"
        ob_dir = args.out / "openbof"
        if enh_dir.is_dir() and ob_dir.is_dir():
            enh_map = {p.stem: p for p in enh_dir.glob("*.png")}
            for ob_png in sorted(ob_dir.glob("*.png")):
                if ob_png.stem in enh_map:
                    pair_results.append(
                        compare_pngs(
                            enh_map[ob_png.stem],
                            ob_png,
                            args.out / "compare" / f"{ob_png.stem}.png",
                        )
                    )
    summary["comparisons"] = pair_results

    if args.checkpoints is not None:
        expected = json.loads(args.checkpoints.read_text(encoding="utf-8"))
        actual = summary.get("openbof", {}).get("checkpoints", {})
        cp_failures = check_checkpoints(actual, expected)
        summary["checkpoint_failures"] = cp_failures
        failures.extend(cp_failures)

    summary["ok"] = len(failures) == 0
    summary_path = args.out / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        f"Wrote {summary_path} (ok={summary['ok']}, pairs={len(pair_results)}, failures={len(failures)})"
    )
    if args.strict and failures:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
