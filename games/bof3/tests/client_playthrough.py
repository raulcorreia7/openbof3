"""Drive the installed game module through the GPU host's offscreen input stream."""

import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib
from contextlib import contextmanager
from pathlib import Path


def check_capture(path: Path, *, terrain: bool = False) -> bytes:
    data = path.read_bytes()
    assert data.startswith(b"\x89PNG\r\n\x1a\n"), path
    width, height, depth, kind = struct.unpack_from(">IIBB", data, 16)
    assert width > 0 and height > 0 and depth == 8 and kind in (2, 6), path
    compressed = bytearray()
    offset = 8
    while offset < len(data):
        size, chunk = struct.unpack_from(">I4s", data, offset)
        if chunk == b"IDAT":
            compressed.extend(data[offset + 8 : offset + 8 + size])
        offset += size + 12
    pixels = zlib.decompress(compressed)
    stride = 1 + width * (4 if kind == 6 else 3)
    assert len(pixels) == height * stride, path
    # A flat image has at most five filtered rows plus the initial scanline.
    rows = {pixels[i : i + stride] for i in range(0, len(pixels), stride)}
    assert len(rows) > 6, f"Blank capture {path}"
    if terrain:
        # A map can fail to draw while its HUD and actors still produce a varied PNG.
        # Check the outer quarters, excluding the top and bottom UI bands.
        strips = {
            pixels[i + 1 : i + stride // 4] + pixels[i + stride * 3 // 4 : i + stride]
            for i in range((height // 5) * stride, (height * 4 // 5) * stride, stride)
        }
        assert len(strips) > 6, f"Blank terrain in {path}"
    return hashlib.sha256(pixels).digest()


@contextmanager
def client(executable: Path, output: Path, profile: Path, *options):
    args = [executable, "--offscreen", "--profile", profile, *options]
    with subprocess.Popen(
        args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
    ) as process:

        def step(key="none", frames=1, shot="", **expected):
            capture = output / f"{shot}.png" if shot else ""
            print(key, frames, capture, file=process.stdin, flush=True)
            for line in process.stdout:
                if line.startswith("FRAME "):
                    state = dict(pair.split("=", 1) for pair in line.split()[1:])
                    break
                print(line, end="")
            else:
                raise RuntimeError(f"Client exited during {key}")
            print(key, line.strip(), flush=True)
            if capture:
                assert capture.is_file(), capture
            for field, value in expected.items():
                assert state[field] == str(value), (key, field, value, state)
            return state

        try:
            yield step
        finally:
            process.stdin.close()
        if process.wait() != 0:
            raise subprocess.CalledProcessError(process.returncode, args)


def adjust(step):
    step("right", editing=0)
    step("confirm", editing=1)
    step("right", editing=1)
    return step("confirm", editing=0)


def menus(step):
    step("menu", shot="menu", mode="Menu")
    step("confirm", mode="Party")
    step("right", editing=0)
    step("confirm", editing=1)
    step("right", editing=1)
    step("cancel", mode="Party", editing=0)
    step("cancel", mode="Menu")
    for page in (
        "Items",
        "Equipment",
        "Skills",
        "Master",
        "Shop",
        "Inn",
        "Camp",
        "Fishing",
        "FairyVillage",
        "Minigame",
        "WorldMap",
    ):
        step("down")
        opened = step("confirm", mode=page)
        if page == "Fishing":
            step("confirm", 10, mode=page, shot="fishing")
            for _ in range(8):
                catch = step("confirm", 23, mode=page)
                if "points" in catch["banner"]:
                    break
            assert int(catch["currency"]) > int(opened["currency"]), catch
        elif page == "FairyVillage":
            step("down")
            adjust(step)
            step("up")
            step("confirm", mode=page, shot="village")
        elif page == "Minigame":
            step("confirm")
            for _ in range(3):
                step("down")
            step("confirm")
            step("up")
            step("up")
            step("confirm")
            step("down")
            plated = step("confirm", mode=page)
            assert "400_/_400" in plated["banner"], plated
            step("down")
            step("down")
            for _ in range(5):
                desert = step("confirm", mode=page)
            assert "oasis" in desert["banner"], desert
        elif page == "Camp":
            step("confirm", mode=page)
        elif page == "Equipment":
            step("down")
            equipped = step("confirm", mode=page)
            assert "Equipped" in equipped["banner"], equipped
        elif page == "Master":
            step("down")
            pupil = adjust(step)
            assert "Apprenticed" in pupil["banner"], pupil
        elif page == "Inn":
            rested = step("confirm", mode="Inn")
            assert int(rested["currency"]) < int(opened["currency"]), rested
        step("cancel", mode="Menu")
    step("down")
    step("confirm", mode="Settings", speed=1)
    step("right", speed=1, editing=0)
    step("confirm", speed=1, editing=1)
    step("right", speed=1, editing=1)
    step("cancel", speed=1, editing=0)
    step("confirm", editing=1)
    step("right", speed=1, editing=1)
    step("confirm", speed=2, editing=0)
    step("cancel", mode="Menu")
    step("down")
    step("down")
    step("confirm", mode="Cheats")
    adjust(step)
    step("cancel", mode="Menu")
    for _ in range(3):
        step("up")
    step("confirm", mode="WorldMap")
    step("down")
    destination = step("confirm", mode="Field")
    assert destination["area"] != "area003", destination
    step("load", mode="Field", area="area003")


def battle(step, *, boss=False):
    if boss:
        step("menu", mode="Menu")
        for _ in range(4):
            step("up")
        step("confirm", mode="Boss")
        start = step("confirm", mode="Battle", shot="boss")
    else:
        start = step("battle", shot="battle", mode="Battle")
        for index, effect in ((2, "learned"), (3, "stole")):
            for _ in range(index):
                step("down")
            action = step("confirm", mode="Battle")
            assert effect in action["banner"], action
    for _ in range(4):
        step("down")
    step("confirm", mode="Battle")
    if boss:
        step("up")
        step("up")  # Last unlocked gene is the mod's Aurora.
    step("confirm")
    step("down" if boss else "up")
    fusion = step("confirm", mode="Battle")
    form = "custom_aurora" if boss else "flame_whelp"
    assert form in fusion["banner"], fusion
    for _ in range(40):
        result = step("confirm", mode="Battle")
        if "Victory" in result["banner"]:
            break
    assert "EXP" in result["banner"] and "Zenny" in result["banner"], result
    assert int(result["currency"]) > int(start["currency"]), result
    step("confirm", mode="DevGym" if boss else "Field")


def field(step, profile):
    step(shot="title", mode="Title", areas=200, items=306)
    initial = step("confirm", shot="field", mode="Field", area="area003", party=3)
    moved = step("right", 12, mode="Field")
    assert moved["x"] != initial["x"] or moved["z"] != initial["z"]
    step("shop", mode="Shop")
    bought = step("confirm", mode="Shop")
    assert int(bought["currency"]) < int(moved["currency"])
    step("cancel", mode="Field")
    saved = step("save", saves=1)
    diary = profile / "SaveDiary.dat"
    payload = diary.read_bytes()
    assert payload
    expected = {
        key: saved[key]
        for key in ("mode", "area", "x", "z", "currency", "party", "level", "hp")
    }
    changed = step("left", 12)
    restored = step("rewind")
    assert changed["x"] != restored["x"] or changed["z"] != restored["z"]
    step("shop", mode="Shop")
    spent = step("confirm", mode="Shop")
    assert int(spent["currency"]) < int(saved["currency"])
    step("cancel", mode="Field")
    step("load", **expected)
    step("save", saves=2)
    assert diary.read_bytes() == payload
    reloaded = step("module", **expected)
    assert int(reloaded["generation"]) > int(saved["generation"])
    menus(step)
    battle(step)
    report = step("share", share=1)
    assert int(report["audio"]) > 0 and int(report["audible"]) > 0, report
    with zipfile.ZipFile(next(profile.rglob("*.share.zip"))) as bundle:
        assert bundle.namelist() and bundle.testzip() is None
        assert diary.name not in bundle.namelist()
    return initial


def modded(step, pack, profile, initial):
    for _ in range(3):
        step("down")
    step("confirm", shot="mods", mode="Mods")

    adjust(step)  # Disable boost. Power disappears and Tactics becomes the next row.
    step("down")
    step("confirm", mode="Mods", editing=0)
    adjust(step)  # Stance
    step("down")
    step("confirm", mode="Mods", editing=0)
    adjust(step)  # Nested Focus bonus
    step("cancel", mode="Mods")
    step("cancel", mode="Mods")
    step("up")
    adjust(step)  # Restore Boost.
    step("down")
    adjust(step)  # Power
    preferences = next(profile.glob("mod-*.toml")).read_text().splitlines()
    committed = {"power = 3", "extra = 5", "stance = 2", "boost = 1"}
    assert committed <= set(preferences), preferences
    step("down")
    step("down")
    step("confirm", banner="Astral_power_x3")
    script = pack / "scripts/control.luau"
    script.write_text(script.read_text().replace("Astral power x", "Sky power x"))
    step("reload", mode="Mods", reloads=1)
    step("up")
    step("confirm", banner="Sky_power_x3")
    step("cancel", mode="Title")
    step("down")
    gym = step(
        "confirm", shot="dev_gym", mode="DevGym", area="dev_gym", party=6, level=500
    )
    assert int(gym["masters"]) == int(initial["masters"]) + 1, gym
    assert int(gym["genes"]) > 18, gym
    battle(step, boss=True)
    step("battle", mode="Enemy")
    step("down")
    step("confirm", mode="Battle")
    step("cancel")
    step("confirm", mode="Battle", banner="Escaped")
    step("confirm", mode="DevGym")
    step("save", saves=1)
    step("module", area="dev_gym", party=6, level=500, mode="DevGym")


def sweep_areas(step, output: Path):
    """Visit every retail map in order, through the same inputs as the World Map menu."""
    started = time.monotonic()
    total = int(step(mode="Title")["areas"])
    assert total == 200
    start = step("confirm", mode="Field", area="area003")
    step("right", 40)
    loot = int(start["currency"]) + 150
    step("confirm", mode="Field", currency=loot)
    step("save")
    step("load", mode="Field", currency=loot)
    step("confirm", mode="Field", currency=loot)
    step("left", 86)
    step("confirm", mode="Shop")
    step("cancel", mode="Field")
    step("right", 46)
    step("up", 57)
    step("confirm", mode="Field", area="area004")
    previews = set()
    for i in range(total):
        step("menu", mode="Menu")
        for _ in range(9):
            step("up")
        step("confirm", mode="WorldMap")
        if i == 0:
            for _ in range(4):
                step("up")
        else:
            step("down")
        shot = f"field-{i:03}"
        name = f"area{i:03}"
        state = step("confirm", shot=shot, mode="Field", area=name)
        check_capture(output / f"{shot}.png", terrain=True)
        moved = step("right", 2, mode="Field", area=name)
        if (moved["x"], moved["z"]) == (state["x"], state["z"]):
            previews.add(name)
    print(
        f"{total} areas rendered, {total - len(previews)} moved, "
        f"{len(previews)} previews in {time.monotonic() - started:.2f}s: {sorted(previews)}"
    )
    # These USA-disc maps contain no ordinary walkable cells.
    assert previews == {
        f"area{index:03}" for index in (25, 30, 31, 89, 129, 149, 186, 189, 190)
    }


def offline_gym(step):
    step("confirm", mode="Title", areas=0)
    step("down")
    step("down")
    step("confirm", mode="Settings")
    step("down")
    adjust(step)
    step("cancel", mode="Title")
    step("none", 160, shot="offline-title")
    step("down")
    step("down")
    step("confirm", mode="DevGym", area="dev_gym", shot="offline-gym")
    step("save", saves=1)
    step("module", area="dev_gym", mode="DevGym")
    step("menu")
    for _ in range(4):
        step("up")
    step("confirm", mode="Boss")
    step("up")
    step("confirm", mode="Battle")
    for _ in range(30):
        step("up")
        step("up")  # Defend until the boss defeats the party.
        result = step("confirm", mode="Battle")
        if result["banner"] == "Defeat":
            break
    step(shot="defeat", mode="Battle", banner="Defeat", hp=0)
    step("confirm", mode="Title")
    step("down")
    step("confirm", mode="DevGym", hp=100)


def main(executable: Path, output: Path, areas: bool = False, offline: bool = False):
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    if offline:
        os.environ.pop("BOF3_DISC", None)
    elif not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to exercise the client on a supplied disc.")
        return 77
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        os.environ.pop(name, None)
    os.environ.update(
        SDL_VIDEO_DRIVER="offscreen",
        SDL_AUDIO_DRIVER="dummy",
        PULSE_SERVER="/dev/null",
        PIPEWIRE_REMOTE="/dev/null",
    )
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"
        if areas or offline:
            with client(executable, run, profile) as step:
                if offline:
                    offline_gym(step)
                else:
                    sweep_areas(step, run)
            for path in run.glob("*.png"):
                if offline:
                    check_capture(path)
                path.replace(output / path.name)
            return 0
        with client(executable, run, profile) as step:
            initial = field(step, profile)
        for width, height in ((960, 720), (1920, 540), (540, 960)):
            size = f"{width}x{height}"
            with client(executable, run, profile, "--size", size) as step:
                step("down", mode="Title")
                state = step("confirm", mode="Field", area="area003", currency=1488)
                turned = step("next", shot=f"camera-{size}", mode="Field")
                assert (state["x"], state["z"]) == (turned["x"], turned["z"])
                data = (run / f"camera-{size}.png").read_bytes()
                assert struct.unpack_from(">II", data, 16) == (width, height)
        pack = shutil.copytree(
            Path(__file__).resolve().parents[1] / "packs/astral", run / "astral"
        )
        with client(executable, run, profile, "--mod", pack) as step:
            modded(step, pack, profile, initial)
        if shutil.which("ffmpeg"):
            movie = run / "intro.mpg"
            args = (
                "ffmpeg -v error -f lavfi -i testsrc2=s=320x240:r=25 "
                "-f lavfi -i sine=sample_rate=44100 "
                "-t 1 -threads 1 -vcodec mpeg1video -acodec mp2"
            )
            subprocess.run([*args.split(), movie], check=True)
            with client(executable, run, profile, "--movie", movie) as step:
                movie_frame = step("none", 10, shot="movie")
                assert int(movie_frame["movie"]) > 0
                step("cancel", mode="Title")
        captures = list(run.glob("*.png"))
        distinct = {check_capture(path) for path in captures}
        assert len(distinct) == len(captures) >= 7, captures
        for path in captures:
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--offline", action="store_true", help="Exercise the gym without a disc"
    )
    mode.add_argument(
        "--areas", action="store_true", help="Run the full retail field sweep only"
    )
    args = parser.parse_args()
    sys.exit(
        main(args.executable.resolve(), args.output.resolve(), args.areas, args.offline)
    )
