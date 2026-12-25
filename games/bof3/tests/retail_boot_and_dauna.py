"""Real-disc interactive E2E test: Capcom STR -> Title -> StartMenu -> NameEntry -> Config -> Dauna Mine."""

from __future__ import annotations

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile
from contextlib import chdir
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from disc_source import resolve_disc
from parity.png import decode_png_rgba
from parity.runners import headless_env


def check_disc_paths() -> None:
    with (
        tempfile.TemporaryDirectory() as temp,
        chdir(temp),
        patch.dict(os.environ, HOME=temp),
    ):
        folder = Path("Downloads/Breath of Fire III (USA)")
        folder.mkdir(parents=True)
        pasted = r"~/Downloads/Breath\ of\ Fire\ III\ \(USA\)/"
        assert resolve_disc("") == ""
        assert resolve_disc(pasted) == str(folder.resolve())
        assert resolve_disc(str(folder)) == str(folder.resolve())
        url = folder.resolve().as_uri()
        assert resolve_disc(url) == url

        # Existing names win even if their backslashes look like shell escapes.
        exact = Path(pasted).expanduser()
        exact.mkdir()
        assert resolve_disc(pasted) == str(exact.resolve())
        literal = folder / """$HOME "disc" '1' & (2); * [a] #.cue"""
        literal.touch()
        assert resolve_disc(str(literal)) == str(literal.resolve())


def inspect_png(path: Path) -> tuple[int, int, bytes, int]:
    """Hash decoded pixels so PNG filter and compression choices cannot mask duplicates."""
    width, height, rgba = decode_png_rgba(path)
    non_black = sum(
        r > 8 or g > 8 or b > 8
        for r, g, b in zip(rgba[::4], rgba[1::4], rgba[2::4], strict=True)
    )
    return width, height, hashlib.sha256(rgba).digest(), non_black


def run_session(
    executable: Path,
    disc: str,
    profile: Path,
    size: str,
    movie: str,
    commands: list[str],
    pcm: Path | None = None,
    play_audio: bool = False,
    options: tuple[str, ...] = ("--vanilla",),
) -> list[dict[str, str]]:
    """Run openbof offscreen with stdin commands and return parsed FRAME dicts."""
    args = [
        str(executable),
        *options,
        "--offscreen",
        "--movie",
        movie,
        "--size",
        size,
        "--profile",
        str(profile),
        "--disc",
        disc,
    ]
    if not play_audio:
        args.append("--mute-audio")
    if pcm is not None:
        args.extend(["--pcm-out", str(pcm)])
    proc = subprocess.run(
        args,
        input="\n".join(commands) + "\n",
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    assert proc.returncode == 0, (
        proc.returncode,
        proc.stdout[-1000:],
        proc.stderr[-1000:],
    )
    frames = [
        dict(pair.split("=", 1) for pair in line.split()[1:] if "=" in pair)
        for line in proc.stdout.splitlines()
        if line.startswith("FRAME ")
    ]
    assert len(frames) == len(commands), (
        len(frames),
        len(commands),
        proc.stdout[-500:],
    )
    return frames


def _verify_opening_movie(
    executable: Path, disc: str, profile: Path, run_dir: Path, output: Path
) -> None:
    # Exercise every opening tick, including non-skip input, the final black and the first title tick.
    # The independent 24-bit decoder supplies the expected native-size frame digests.
    samples = {
        1: "37173959fdf236e4fb21d147ad062dd375fdde0a5640a78187b9d9bd7b26aa75",
        100: "5818b3b3fb16afef12b8e4d4426f6eeed786d70e920cba07590a19be3283d3b4",
        150: "8ff2f315de7c42ab77f5268dfb5f14a0838bf733f2331a332b1acd7635e2432b",
        220: "4d856b7a9008759aff68a0d1cde95b895fb952761719549f339d00d6eda9f543",
    }
    commands = []
    for tick in range(1, 441):
        command = "confirm 1" if tick == 50 else "none 1"
        if tick % 2 == 0 and tick // 2 in samples:
            command += f" {run_dir / f'logo-{tick // 2}.png'}"
        commands.append(command)
    opening = run_session(
        executable,
        disc,
        profile,
        "320x240",
        "disc",
        [*commands, "none 1"],
        play_audio=True,
    )
    for i, frame in enumerate(opening[:-1]):
        assert frame["playing_movie"] == "1" and int(frame["movie"]) == i // 2 + 1, (
            frame
        )
        assert frame["ticks"] == "0" and frame["title_state"] == "0", frame
    assert int(opening[-2]["audible"]) > 0 and opening[-2]["xruns"] == "0", opening[-2]
    assert opening[-1]["playing_movie"] == "0" and opening[-1]["ticks"] == "1", opening[
        -1
    ]
    assert opening[-1]["title_state"] == "1", opening[-1]
    for number, expected in samples.items():
        path = run_dir / f"logo-{number}.png"
        w, h, digest, _ = inspect_png(path)
        assert (w, h) == (320, 240) and digest.hex() == expected, path
        path.replace(output / path.name)


def _verify_interactive_sessions(
    executable: Path, disc: str, profile: Path, run_dir: Path
) -> None:
    # Session 1: 1280x720 widescreen with real disc Capcom STR intro.
    # Gameplay runs on a 30 Hz fixed GameClock while the offscreen host ticks at 60 Hz,
    # so each discrete gameplay button press spans 2 host frames (proving odd-frame edge latching).
    s1_cmds = [
        "none 2",
        "menu 1",
        f"none 24 {run_dir / '01-title-mural.png'}",
        f"menu 2 {run_dir / '02-title-logo.png'}",
        "menu 2",
        f"none 24 {run_dir / '03-start-menu.png'}",
        f"confirm 2 {run_dir / '04-name-entry.png'}",
        f"menu 2 {run_dir / '05-config.png'}",
        "menu 2",
        f"none 20 {run_dir / '06-dauna-widescreen.png'}",
        f"next 2 {run_dir / '08-dauna-rot90.png'}",
        f"left 60 {run_dir / '09-dauna-pan.png'}",
        f"menu 2 {run_dir / '12-camp-menu.png'}",
    ]
    s1 = run_session(executable, disc, profile, "1280x720", "disc", s1_cmds)

    assert s1[0]["playing_movie"] == "1", s1[0]
    assert s1[1]["playing_movie"] == "0" and s1[1]["ticks"] == "1", s1[1]
    assert s1[1]["title_state"] == "1", s1[1]
    assert s1[2]["mode"] == "Title", s1[2]
    assert s1[3]["mode"] == "Title", s1[3]
    assert s1[5]["mode"] == "StartMenu", s1[5]
    assert s1[6]["mode"] == "NameEntry", s1[6]
    assert s1[7]["mode"] == "Config", s1[7]
    assert s1[9]["mode"] == "Field", s1[9]
    assert s1[9]["area"] == "area024", s1[9]
    assert s1[9]["scene"] == "5" and s1[9]["step"] == "0", s1[9]
    assert int(s1[9]["geometry"]) > 100, s1[9]
    assert int(s1[9]["models"]) >= 1, s1[9]

    yaw_before = int(s1[9]["camera_yaw"])
    yaw_after = int(s1[10]["camera_yaw"])
    assert yaw_after == (yaw_before + 90) % 360, (yaw_before, yaw_after)

    x_before, z_before = float(s1[10]["x"]), float(s1[10]["z"])
    x_after, z_after = float(s1[11]["x"]), float(s1[11]["z"])
    assert abs(x_after - x_before) + abs(z_after - z_before) > 1.0, (
        x_before,
        z_before,
        x_after,
        z_after,
    )

    # Session 2: 640x480 4:3 capture of Dauna Mine opening frame for black-box visual verification.
    s2_cmds = [
        "menu 2",
        "menu 2",
        "none 24",
        "confirm 2",
        "menu 2",
        "menu 2",
        f"none 20 {run_dir / '07-dauna-4x3.png'}",
    ]
    s2 = run_session(executable, disc, profile, "640x480", "none", s2_cmds)
    assert s2[-1]["mode"] == "Field" and s2[-1]["area"] == "area024", s2[-1]

    # Session 3: 1280x720 with explicit --aspect 4:3 must pillarbox cleanly (x < 160 and x >= 1120 black).
    s3_cmds = [
        "menu 2",
        "menu 2",
        "none 24",
        "confirm 2",
        "menu 2",
        "menu 2",
        f"none 20 {run_dir / '10-dauna-pillarbox-4x3.png'}",
    ]
    s3 = run_session(
        executable,
        disc,
        profile,
        "1280x720",
        "none",
        s3_cmds,
        options=("--vanilla", "--aspect", "4:3"),
    )
    assert s3[-1]["mode"] == "Field" and s3[-1]["area"] == "area024", s3[-1]

    # Session 4: 1280x720 with --internal-res 1x --filter crt --scale integer exercises scaled present pass.
    s4_cmds = [
        "menu 2",
        "menu 2",
        "none 24",
        "confirm 2",
        "menu 2",
        "menu 2",
        f"none 20 {run_dir / '11-dauna-1x-crt.png'}",
    ]
    s4 = run_session(
        executable,
        disc,
        profile,
        "1280x720",
        "none",
        s4_cmds,
        options=(
            "--vanilla",
            "--internal-res",
            "1x",
            "--filter",
            "crt",
            "--scale",
            "integer",
        ),
    )
    assert s4[-1]["mode"] == "Field" and s4[-1]["area"] == "area024", s4[-1]

    # Session 5: 1280x720 battle scene capture via --dev-mode enter_battle on Dauna Mine.
    s5_cmds = [
        "menu 2",
        "menu 2",
        "none 24",
        "confirm 2",
        "menu 2",
        "menu 2",
        "none 10",
        "dev game enter_battle 1",
        f"none 10 {run_dir / '13-battle-scene.png'}",
    ]
    s5 = run_session(
        executable,
        disc,
        profile,
        "1280x720",
        "none",
        s5_cmds,
        options=("--dev-mode",),
    )
    assert s5[-1]["mode"] == "Battle", s5[-1]


def _verify_pillarbox_borders(path: Path) -> None:
    width, height, rgba = decode_png_rgba(path)
    assert (width, height) == (1280, 720), (width, height)
    left_non_black = 0
    right_non_black = 0
    center_non_black = 0
    for y in range(0, height, 4):
        row = y * width * 4
        for x in range(0, 156, 4):
            off = row + x * 4
            if rgba[off] > 4 or rgba[off + 1] > 4 or rgba[off + 2] > 4:
                left_non_black += 1
        for x in range(1124, width, 4):
            off = row + x * 4
            if rgba[off] > 4 or rgba[off + 1] > 4 or rgba[off + 2] > 4:
                right_non_black += 1
        for x in range(200, 1080, 8):
            off = row + x * 4
            if rgba[off] > 8 or rgba[off + 1] > 8 or rgba[off + 2] > 8:
                center_non_black += 1
    assert left_non_black == 0 and right_non_black == 0, (
        left_non_black,
        right_non_black,
    )
    assert center_non_black > 500, center_non_black


def _verify_captures(run_dir: Path, output: Path) -> None:
    expected_names = [
        "01-title-mural.png",
        "02-title-logo.png",
        "03-start-menu.png",
        "04-name-entry.png",
        "05-config.png",
        "06-dauna-widescreen.png",
        "07-dauna-4x3.png",
        "08-dauna-rot90.png",
        "09-dauna-pan.png",
        "10-dauna-pillarbox-4x3.png",
        "11-dauna-1x-crt.png",
        "12-camp-menu.png",
        "13-battle-scene.png",
    ]
    _verify_pillarbox_borders(run_dir / "10-dauna-pillarbox-4x3.png")
    payloads: set[bytes] = set()
    for name in expected_names:
        path = run_dir / name
        assert path.is_file(), f"missing capture: {name}"
        w, h, payload, non_black = inspect_png(path)
        if name == "07-dauna-4x3.png":
            assert (w, h) == (640, 480), (name, w, h)
        else:
            assert (w, h) == (1280, 720), (name, w, h)
        assert non_black > 500, (
            f"capture appears blank/black: {name} (non_black={non_black})"
        )
        payloads.add(payload)
        path.replace(output / name)
    assert len(payloads) == len(expected_names), (
        f"expected all {len(expected_names)} captures to be visually distinct"
    )


def main(executable: Path, output: Path) -> int:
    if not __debug__:
        raise RuntimeError("This test requires Python assertions")
    check_disc_paths()
    disc = resolve_disc(os.getenv("BOF3_DISC", ""))
    if not disc:
        print("Set BOF3_DISC to exercise the retail boot & Dauna Mine E2E test.")
        return 77

    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run_dir = Path(temp)
        profile = run_dir / "profile"
        _verify_opening_movie(executable, disc, profile, run_dir, output)
        _verify_interactive_sessions(executable, disc, profile, run_dir)
        _verify_captures(run_dir, output)

    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    parsed = parser.parse_args()
    raise SystemExit(main(parsed.executable.resolve(), parsed.output.resolve()))
