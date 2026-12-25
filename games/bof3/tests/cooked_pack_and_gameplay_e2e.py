"""End-to-end cooked-pack (.pk4) campaign boot & RmlUi/HD-2D verification."""

from __future__ import annotations

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from disc_source import resolve_disc
from parity.png import decode_png_rgba
from parity.runners import headless_env


def _inspect_png(path: Path) -> tuple[int, int, bytes, int]:
    width, height, rgba = decode_png_rgba(path)
    non_black = sum(
        r > 8 or g > 8 or b > 8
        for r, g, b in zip(rgba[::4], rgba[1::4], rgba[2::4], strict=True)
    )
    return width, height, hashlib.sha256(rgba).digest(), non_black


def _run_checked(
    args: list[str], stdin_text: str | None = None
) -> subprocess.CompletedProcess[str]:
    proc = subprocess.run(
        args,
        input=stdin_text,
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    assert proc.returncode == 0, (
        args,
        proc.returncode,
        proc.stdout[-1200:],
        proc.stderr[-1200:],
    )
    return proc


def _parse_frames(stdout: str, expected_count: int) -> list[dict[str, str]]:
    frames = [
        dict(pair.split("=", 1) for pair in line.split()[1:] if "=" in pair)
        for line in stdout.splitlines()
        if line.startswith("FRAME ")
    ]
    assert len(frames) == expected_count, (len(frames), expected_count, stdout[-600:])
    return frames


def _cook_and_verify_pack(executable: Path, disc: str, pack_path: Path) -> None:
    cooker = Path(__file__).resolve().parents[3] / "tools" / "cook" / "openbof_cook.py"
    _run_checked([str(executable), "--disc", disc, "--cook-pack", str(pack_path)])
    assert pack_path.is_file() and pack_path.stat().st_size > 0, pack_path
    _run_checked([sys.executable, "-B", str(cooker), "verify", str(pack_path)])


def _verify_client_pack_boot(
    executable: Path,
    pack_path: Path,
    profile: Path,
    run_dir: Path,
    ui_backend: str,
    capture_name: str,
) -> dict[str, str]:
    shot = run_dir / capture_name
    rot_shot = run_dir / f"rot-{capture_name}"
    cmds = [
        "menu 2",
        "none 2",
        "menu 2",
        "none 40",
        "confirm 2",
        "none 2",
        "menu 2",
        "none 2",
        "menu 2",
        f"none 20 {shot}",
        f"next 2 {rot_shot}",
    ]
    args = [
        str(executable),
        "--offscreen",
        "--movie",
        "none",
        "--size",
        "1280x720",
        "--profile",
        str(profile),
        "--pack",
        str(pack_path),
        "--adapter",
        str(run_dir / "absent_bof3_importer.so"),
        "--ui-backend",
        ui_backend,
        "--mute-audio",
    ]
    proc = _run_checked(args, stdin_text="\n".join(cmds) + "\n")
    frames = _parse_frames(proc.stdout, len(cmds))
    field_frame = frames[-2]
    rot_frame = frames[-1]
    assert field_frame["mode"] == "Field", field_frame
    assert field_frame["area"] == "area024", field_frame
    assert int(field_frame["geometry"]) > 100, field_frame
    assert int(field_frame["models"]) >= 1, field_frame
    w1, h1, d1, nb1 = _inspect_png(shot)
    w2, h2, d2, nb2 = _inspect_png(rot_shot)
    assert (w1, h1) == (1280, 720) and nb1 > 500, (shot, w1, h1, nb1)
    assert (w2, h2) == (1280, 720) and nb2 > 500, (rot_shot, w2, h2, nb2)
    assert d1 != d2, f"expected camera rotation to change pixels for {ui_backend}"
    return rot_frame


def _verify_headless_pack_boot(headless: Path, game_lib: Path, pack_path: Path) -> None:
    if not headless.is_file() or not game_lib.is_file():
        return
    _run_checked(
        [
            str(headless),
            "--pack",
            str(pack_path),
            "--game",
            str(game_lib),
            "--ticks",
            "60",
        ]
    )


def main(executable: Path, headless: Path, game_lib: Path, output: Path) -> int:
    if not __debug__:
        raise RuntimeError("This test requires Python assertions")
    disc = resolve_disc(os.getenv("BOF3_DISC", ""))
    if not disc:
        print("Set BOF3_DISC to exercise cooked-pack E2E verification.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run_dir = Path(temp)
        pack_path = run_dir / "bof3_campaign.pk4"
        _cook_and_verify_pack(executable, disc, pack_path)
        _verify_headless_pack_boot(headless, game_lib, pack_path)
        _verify_client_pack_boot(
            executable,
            pack_path,
            run_dir / "profile-overlay",
            run_dir,
            "overlay",
            "dauna-cooked-overlay.png",
        )
        _verify_client_pack_boot(
            executable,
            pack_path,
            run_dir / "profile-rml",
            run_dir,
            "rml",
            "dauna-cooked-rml.png",
        )
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("headless", type=Path)
    parser.add_argument("game_lib", type=Path)
    parser.add_argument("output", type=Path)
    parsed = parser.parse_args()
    raise SystemExit(
        main(
            parsed.executable.resolve(),
            parsed.headless.resolve(),
            parsed.game_lib.resolve(),
            parsed.output.resolve(),
        )
    )
