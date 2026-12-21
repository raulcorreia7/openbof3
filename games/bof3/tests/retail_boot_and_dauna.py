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
from replay_runner.recording import check_client_timeline, recording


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
    legacy: Path | None = None,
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
    if legacy is not None:
        args.extend(["--game", str(legacy), "--adapter", str(legacy)])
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


def check_transition(executable: Path, disc: str, run_dir: Path, output: Path) -> None:
    """Check that the real title input loads the Start overlay in the client."""
    fixture, timeline = recording(Path(__file__).parent / "replays/new-game.replay")
    commands = []
    shots = {}
    for line in timeline:
        key, count, *label = line.split()
        command = f"{key} {count}"
        if label:
            path = run_dir / f"{label[0]}.png"
            shots[len(commands)] = path
            command += f" {path}"
        commands.append(command)
    pcm = run_dir / "new-game.pcm"
    frames = run_session(
        executable, disc, run_dir / "session", "1280x960", "none", commands, pcm=pcm
    )
    assert hashlib.sha256(pcm.read_bytes()).hexdigest() == fixture["pcm_sha256"]
    for name in ("card1.mcr", "card2.mcr"):
        card = (run_dir / "session" / "saves" / name).read_bytes()
        assert len(card) == 131072 and card.startswith(b"MC")
    assert all(f["mode"] == "Session" and f["stubs"] == "0" for f in frames), frames
    assert {
        path.stem: [int(frames[i]["ticks"]), frames[i]["area"]]
        for i, path in shots.items()
    } == fixture["markers"]
    by_tick = {int(f["ticks"]): f["area"] for f in frames}
    assert all(by_tick[tick] == area for tick, area in fixture["images"])
    # The original dispatches on alternate display ticks. Start skips the
    # last banner ticks, then a later Start leaves the prompt.
    title = {
        int(frame["ticks"]): (int(frame["title_phase"]), int(frame["title_ticks"]))
        for frame in frames
        if "title_phase" in frame
    }
    assert title[883] == (1, 0)
    assert title[1601] == (2, 14)
    assert title[1901] == (3, 751)
    assert title[2501] == (3, 451)
    payloads = set()
    for i, path in shots.items():
        assert int(frames[i]["samples"]) > 0
        w, h, payload, non_black = inspect_png(path)
        assert (w, h) == (1280, 960) and non_black > 500, path
        payloads.add(payload)
        path.replace(output / path.name)
    assert len(payloads) == 4
    check_menu_repeat(executable, disc, run_dir, output, timeline)


def check_menu_repeat(
    executable: Path, disc: str, run_dir: Path, output: Path, timeline: list[str]
) -> None:
    # Replay the same title input through Name Entry. Only a held direction
    # should reveal the new cadence. Compare pixels after the cursor settles.
    menu = Path(__file__).resolve().parents[1] / "packs/quick_menus"
    for label, vanilla in (("normal", True), ("quick", False)):
        profile = run_dir / label
        before, after = output / f"{label}-start.png", output / f"{label}-held.png"
        inputs = [" ".join(line.split()[:2]) for line in timeline]
        inputs[-1] += f" {before}"
        inputs.extend(["right 45", f"none 8 {after}", "reload 1"])
        options = ("--capture-only", "--mod", str(menu)) + (
            ("--vanilla",) if vanilla else ()
        )
        result = run_session(
            executable, disc, profile, "1280x960", "none", inputs, options=options
        )
        assert all(frame["stubs"] == "0" for frame in result)
        assert int(result[-1]["reloads"]) == int(not vanilla)
        # Count actual moves in the game module. A static cursor or an unrelated
        # animation change must not pass the held-button comparison.
        assert int(result[-4]["name_column"]) == 0
        assert int(result[-2]["name_column"]) == (5 if vanilla else 9)
        assert inspect_png(before) == inspect_png(output / "name_entry.png")
        assert inspect_png(after)[3] > 500
    assert inspect_png(output / "normal-held.png") != inspect_png(
        output / "quick-held.png"
    )

    # Long mod timers must survive both the yielding loader and the next
    # dispatch. A 16-bit truncation in either direction would wrap here.
    timers = run_dir / "timers"
    (timers / "scripts").mkdir(parents=True)
    (timers / "pack.toml").write_bytes((menu / "pack.toml").read_bytes())
    (timers / "scripts/data.luau").write_text(
        '--!strict\ndata.extend({{type="timing", id="campaign", title_banner=100000, title_prompt=90000}})\n'
    )
    extended = run_session(
        executable,
        disc,
        run_dir / "extended",
        "320x240",
        "none",
        ["none 907", "none 1", "none 2", "menu 12"],
        options=("--capture-only", "--mod", str(timers)),
    )
    assert [(int(f["title_phase"]), int(f["title_ticks"])) for f in extended] == [
        (1, 0),
        (2, 100000),
        (2, 99999),
        (3, 89995),
    ], extended
    assert all(f["stubs"] == "0" for f in extended)


def check_menu_label(executable: Path, disc: str, run_dir: Path, output: Path) -> None:
    # Stop at the Config screen just before the recorded confirmation.
    # The label mod must preserve all pixels outside the Quit button.
    _, mine = recording(Path(__file__).parent / "replays/dauna-exit.replay")
    config, ticks = [], 0
    for line in mine:
        key, count, *_ = line.split()
        length = min(int(count), 2235 - ticks)
        config.append(f"{key} {length}")
        ticks += length
        if ticks == 2235:
            break
    menu = Path(__file__).resolve().parents[1] / "packs/quick_menus"
    labels = menu.parent / "menu_labels"
    pixels = []
    for label, flags in (("original", ("--vanilla",)), ("modded", ())):
        shot = output / f"{label}-config.png"
        commands = [*config[:-1], f"{config[-1]} {shot}"]
        result = run_session(
            executable,
            disc,
            run_dir / label,
            "320x240",
            "none",
            commands,
            options=(
                "--capture-only",
                "--mod",
                str(labels),
                "--mod",
                str(menu),
                *flags,
            ),
        )
        assert (
            result[-1]["ticks"] == "2235" and result[-1]["area"] == "emi/etc/start/09"
        )
        assert all(frame["stubs"] == "0" for frame in result)
        w, h, rgba = decode_png_rgba(shot)
        assert (w, h) == (320, 240)
        pixels.append(rgba)
    changed = [i // 4 for i, (a, b) in enumerate(zip(*pixels, strict=True)) if a != b]
    assert changed and all(
        112 <= i % 320 < 157 and 38 <= i // 320 < 58 for i in changed
    )


def check_movie(executable: Path, disc: str, run_dir: Path, output: Path) -> None:
    # The uninterrupted movie fades to a uniform black frame before the title.
    movie = run_dir / "movie.png"
    fade = run_dir / "fade.png"
    audio = run_session(
        executable,
        disc,
        run_dir / "movie",
        "1280x960",
        "none",
        ["none 200", "confirm 12", f"none 188 {movie}", f"none 200 {fade}"],
        play_audio=True,
    )
    assert audio[2]["area"] == "exe/slus_004_22", audio
    skipped = run_session(
        executable,
        disc,
        run_dir / "movie",
        "320x240",
        "none",
        ["none 200", "menu 12", "none 188"],
    )
    assert skipped[-1]["area"] == "emi/etc/game/01", skipped
    assert int(audio[-1]["audible"]) > 0 and int(audio[-1]["pcm"]) > 0, audio
    assert audio[-1]["dropped_pcm"] == "0", audio
    assert audio[-1]["xruns"] == "0", audio
    assert inspect_png(movie)[3] > 500
    assert inspect_png(fade)[3] == 0
    for path in (movie, fade):
        path.replace(output / path.name)


def check_corrupt_card(executable: Path, disc: str, run_dir: Path) -> None:
    # Reject corrupt cards before a session can overwrite them with blank data.
    bad_card = run_dir / "movie/saves/card1.mcr"
    bad_card.write_bytes(b"damaged")
    proc = subprocess.run(
        [
            str(executable),
            "--disc",
            disc,
            "--profile",
            str(run_dir / "movie"),
            "--offscreen",
            "--mute-audio",
        ],
        input="",
        env=headless_env(),
        capture_output=True,
        text=True,
        check=False,
    )
    assert proc.returncode != 0 and "Could not open save cards" in proc.stderr, (
        proc.stderr
    )
    assert bad_card.read_bytes() == b"damaged"


def check_scene_progress(
    executable: Path, disc: str, run_dir: Path, output: Path
) -> None:
    route = Path(__file__).parent / "replays/save-and-load.replay"
    case, timeline = recording(route, through="train_cage")
    shot = run_dir / "train_cage.png"
    commands = [" ".join(line.split()[:2]) for line in timeline]
    commands[-1] += f" {shot}"
    pcm = run_dir / "train.pcm"
    frames = run_session(
        executable,
        disc,
        run_dir / "train",
        "1280x960",
        "none",
        commands,
        pcm=pcm,
        options=("--vanilla", "--capture-only"),
    )
    samples = [(int(f["ticks"]), f["area"], int(f["stubs"])) for f in frames]
    failures = check_client_timeline(samples, case)
    assert not failures, failures
    fields = ("chapter", "chapter_step", "chapter_substep", "script0")
    progress = {int(f["ticks"]): tuple(int(f[key]) for key in fields) for f in frames}
    assert progress[7187] == (0, 5, 15, 5)
    assert progress[9747] == (0, 0, 0, 8)
    assert progress[12253] == (0, 6, 12, 11)
    assert progress[16300] == (0, 0, 0, 3)
    assert progress[18100] == (0, 7, 3, 13)
    assert progress[21100] == (0, 10, 3, 0)
    # Pinned Enhanced output through the cage scene, before the next input.
    assert (
        inspect_png(shot)[2].hex()
        == "3356e7a42ae03b87b0c9ee0ad0d8e20ea526b73e7db52e4b69970f6a943fc987"
    )
    with pcm.open("rb") as stream:
        assert (
            hashlib.file_digest(stream, "sha256").hexdigest()
            == "4f4f54f25ab4d233a51f97793a2bd1cf75b2c2e39c34e9f9ba7c4909ae12b296"
        )
    shot.replace(output / shot.name)


def main(executable: Path, output: Path, legacy: Path | None) -> int:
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
            legacy,
            play_audio=True,
        )
        for i, frame in enumerate(opening[:-1]):
            assert (
                frame["playing_movie"] == "1" and int(frame["movie"]) == i // 2 + 1
            ), frame
            assert frame["ticks"] == "0" and frame["title_state"] == "0", frame
        assert int(opening[-2]["audible"]) > 0 and opening[-2]["xruns"] == "0", opening[
            -2
        ]
        assert opening[-1]["playing_movie"] == "0" and opening[-1]["ticks"] == "1", (
            opening[-1]
        )
        assert opening[-1]["title_state"] == "1", opening[-1]
        for number, expected in samples.items():
            path = run_dir / f"logo-{number}.png"
            w, h, digest, _ = inspect_png(path)
            assert (w, h) == (320, 240) and digest.hex() == expected, path
            path.replace(output / path.name)

        # Session 1: 1280x720 widescreen with real disc Capcom STR intro.
        s1_cmds = [
            "none 2",
            "menu 1",
            f"none 24 {run_dir / '01-title-mural.png'}",
            f"menu 1 {run_dir / '02-title-logo.png'}",
            "menu 1",
            f"none 24 {run_dir / '03-start-menu.png'}",
            f"confirm 1 {run_dir / '04-name-entry.png'}",
            f"menu 1 {run_dir / '05-config.png'}",
            "menu 1",
            f"none 20 {run_dir / '06-dauna-widescreen.png'}",
            f"next 1 {run_dir / '08-dauna-rot90.png'}",
            f"left 60 {run_dir / '09-dauna-pan.png'}",
        ]
        s1 = run_session(executable, disc, profile, "1280x720", "disc", s1_cmds, legacy)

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
        assert yaw_after == (yaw_before + 1024) % 4096, (yaw_before, yaw_after)

        x_before, z_before = float(s1[10]["x"]), float(s1[10]["z"])
        x_after, z_after = float(s1[11]["x"]), float(s1[11]["z"])
        assert abs(x_after - x_before) + abs(z_after - z_before) > 1.0, (
            x_before,
            z_before,
            x_after,
            z_after,
        )

        # Session 2: 640x480 4:3 capture of Dauna Mine opening frame for differential parity vs bof3-enhanced.
        s2_cmds = [
            "menu 1",
            "menu 1",
            "none 24",
            "confirm 1",
            "menu 1",
            "menu 1",
            f"none 20 {run_dir / '07-dauna-4x3.png'}",
        ]
        s2 = run_session(executable, disc, profile, "640x480", "none", s2_cmds, legacy)
        assert s2[-1]["mode"] == "Field" and s2[-1]["area"] == "area024", s2[-1]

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
        ]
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
            "expected all 9 captures to be visually distinct"
        )

        if legacy is not None:
            check_transition(executable, disc, run_dir, output)
            check_menu_label(executable, disc, run_dir, output)
            check_movie(executable, disc, run_dir, output)
            check_corrupt_card(executable, disc, run_dir)
            check_scene_progress(executable, disc, run_dir, output)

    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--legacy", type=Path)
    parsed = parser.parse_args()
    raise SystemExit(
        main(parsed.executable.resolve(), parsed.output.resolve(), parsed.legacy)
    )
