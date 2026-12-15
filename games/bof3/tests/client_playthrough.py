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
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        os.environ.pop(name, None)
    os.environ.update(
        SDL_VIDEO_DRIVER="offscreen",
        SDL_AUDIO_DRIVER="dummy",
        PULSE_SERVER="/dev/null",
        PIPEWIRE_REMOTE="/dev/null",
    )
    args = [executable, "--offscreen", "--profile", profile]
    disc = os.getenv("BOF3_DISC")
    if disc:
        args.extend(["--disc", disc])
    args.extend(options)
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
            for _ in range(10):
                catch = step("confirm", mode=page)
                if "points" not in catch["banner"]:
                    catch = step("none", 25, mode=page)
                if "points" in catch["banner"]:
                    break
            assert "points" in catch["banner"], catch
            assert int(catch["held"]) == int(opened["held"]) + 1, catch
        elif page == "FairyVillage":
            step("down")
            adjust(step)
            step("up")
            step("confirm", mode=page, shot="village")
        elif page == "Minigame":
            step("confirm", mode=page, shot="shisu")
            step("cancel", mode=page)
            step("down")
            step("confirm", mode=page, shot="desert")
            step("confirm", mode=page)
            step("cancel", mode=page)
            step("down")
            step("down")
            step("confirm", mode=page, shot="well")
            for depth in range(1, 9):
                bucket = step("confirm", mode=page)
                if "Splash" in bucket["banner"]:
                    break
            assert "Splash" in bucket["banner"], bucket
            for key in ("left", "right", "left", "right"):
                bucket = step(key, mode=page)
            assert "Full!" in bucket["banner"], bucket
            for _ in range(depth):
                reward = step("up", mode=page)
            assert "Received" in reward["banner"] and "Vinegar" in reward["banner"], (
                reward
            )
            step("cancel", mode=page)
            step("down")
            step("confirm", mode=page, shot="cards")
            step("cancel", mode=page)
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
    step("confirm", mode="WorldMap", shot="cedar", region=16, destination=3)
    step("left", destination=23)
    step("right", destination=3)
    step("next", region=33)
    step("previous", region=16)
    step("left", spot=12)
    step("confirm", mode="Fishing", shot="regional-fishing")
    step("cancel", mode="Menu")
    step("confirm", mode="WorldMap")
    step("left", destination=23)
    destination = step("confirm", mode="Field")
    assert destination["area"] != "area003", destination
    step("load", mode="Field", area="area003")


def training_battle(step):
    step("battle", mode="Enemy")
    for _ in range(6):
        step("down")
    step("confirm", mode="Battle", enemy=24, enemy_art=1, can_learn=1)
    for index, result in ((2, "learned"), (3, "stolen")):
        for _ in range(16):
            for _ in range(index):
                step("down")
            action = step("confirm", mode="Battle")
            if int(action[result]):
                break
        assert int(action[result]) == 1, action
    for _ in range(12):
        if "Victory" in step("confirm", mode="Battle")["banner"]:
            break
    step("confirm", mode="DevGym")


def battle(step, *, boss=False):
    if boss:
        step("menu", mode="Menu")
        for _ in range(6):
            step("up")
        step("confirm", mode="Boss")
        start = step("confirm", mode="Battle", shot="boss")
    else:
        start = step("battle", shot="battle", mode="Battle")
        assert int(start["enemy_art"]) > 0, start
    for _ in range(8):
        for _ in range(4):
            step("down")
        choose = step("confirm", mode="Battle")
        if "Only_Ryu" not in choose["banner"]:
            break
        step("down")
        step("down")
        step("confirm", mode="Battle")  # Defend until Ryu's turn.
    assert "Choose_genes" in choose["banner"], choose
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
    step(
        shot="title",
        mode="Title",
        areas=200,
        items=306,
        abilities=228,
        stores=40,
        media=7032,
    )
    state = step("confirm", area="area004", party=1, hp=15, currency=0, held=0)
    seen = set()
    lines = set()
    for _ in range(180):
        seen.add(state["area"])
        if state["mode"] == "Battle":
            break
        shot = ""
        if state["mode"] == "Dialogue":
            line = state["banner"]
            if (
                state["area"] == "area004"
                and "When_magical" in line
                and line not in lines
            ):
                shot = "intro"
            if state["area"] == "area024" and "egg" in line and line not in lines:
                shot = "worker-dialogue"
            lines.add(line)
        state = step("confirm" if state["mode"] == "Dialogue" else "none", shot=shot)
    assert seen == {"area002", "area004", "area031", "area024"}, seen
    assert len(lines) >= 19 and any("chrysm" in line.lower() for line in lines), lines
    mine = step(shot="workers", mode="Battle", enemy=29, enemy_art=2, party_art=1)
    assert int(mine["geometry"]) > 0, mine
    step("down")
    step("confirm")
    won = step("confirm", mode="Battle", currency=0)
    assert "Victory" in won["banner"] and "0_EXP" in won["banner"], won
    step("confirm", mode="Field", area="area024")
    step("save", saves=1)
    step("load", area="area024", party=1, hp=15)
    step("menu")
    for _ in range(12):
        step("up")
    step("confirm", mode="WorldMap", shot="world-map")
    for _ in range(21):
        step("up")
    initial = step("confirm", shot="field", mode="Field", area="area003", party=3)
    moved = step("right", 12, mode="Field")
    assert moved["x"] != initial["x"] or moved["z"] != initial["z"]
    step("shop", mode="Shop")
    bought = step("confirm", mode="Shop")
    assert int(bought["currency"]) < int(moved["currency"])
    step("cancel", mode="Field")
    saved = step("save", saves=2)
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
    step("save", saves=3)
    # The play clock now advances on Save. Replay the same Load + Save from identical bytes.
    replayed = diary.read_bytes()
    assert replayed != payload
    diary.write_bytes(payload)
    step("load", **expected, ticks=saved["ticks"])
    step("save", saves=4)
    assert diary.read_bytes() == replayed
    reloaded = step("module", **expected)
    assert int(reloaded["generation"]) > int(saved["generation"])
    menus(step)
    step("module", speed=2, **expected)
    battle(step)
    step("menu")
    for _ in range(8):
        step("up")
    step("confirm", mode="Media", track=1)
    step("next", track=101)
    step("previous", track=1)
    step("right", track=10)
    step("left", track=1)
    step("confirm", mode="Media", shot="music")
    deadline = time.monotonic() + 10
    while True:
        time.sleep(0.02)
        playing = step("none")
        if playing["active_media"] == "1" or time.monotonic() >= deadline:
            break
    assert playing["active_media"] == "1", playing
    step("cancel", mode="Menu")
    step("cancel", mode="Field")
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
    step("menu", mode="Menu", all_skills=1)
    step("up")
    step("confirm", mode="Chapters", chapters=20, shot="chapters")
    step("up", overlay=19)
    step("down", overlay=0)
    step("cancel", mode="Menu")
    step("up")
    step("confirm", mode="NameEntry", editing=0)
    step("confirm", editing=1, shot="names")
    step("confirm", editing=1)
    step("cancel", editing=0)
    step("cancel", mode="Menu")
    for _ in range(7):
        step("up")
    step("confirm", mode="Cheats")
    step("down")
    step("down")
    step("confirm", editing=1)
    step("left", all_skills=1)
    step("confirm", all_skills=0)
    step("cancel", mode="Menu")
    step("cancel", mode="DevGym")
    training_battle(step)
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
    # Fixed training stations exercise interaction and save logic without altering retail maps.
    for _ in range(4):
        step("down")
    start = step("confirm", mode="DevGym", area="dev_gym")
    step("action", mode="DevGym", banner="Slash____/____Bush")
    step("leader", mode="DevGym", banner="Leader____/____Nina")
    step("leader", mode="DevGym", banner="Leader____/____Rei")
    for _ in range(int(start["party"]) - 3):
        step("leader", mode="DevGym")
    step("leader", mode="DevGym", banner="Leader____/____Ryu")
    step("right", 40)
    loot = int(start["currency"]) + 150
    step("confirm", mode="DevGym", currency=loot)
    step("save")
    step("load", mode="DevGym", currency=loot)
    step("confirm", mode="DevGym", currency=loot)
    step("left", 86)
    step("confirm", mode="Shop")
    step("cancel", mode="DevGym")
    step("right", 46)
    step("up", 57)
    step("confirm", mode="Field", area="area000")
    previews = set()
    for i in range(total):
        step("menu", mode="Menu")
        for _ in range(12):
            step("up")
        step("confirm", mode="WorldMap")
        if i:
            step("down")
        shot = f"field-{i:03}"
        name = f"area{i:03}"
        state = step("confirm", shot=shot, mode="Field", area=name)
        check_capture(output / f"{shot}.png", terrain=True)
        # A retail entrance may be against a wall. Try all directions before declaring a preview.
        for direction in ("right", "left", "up", "down"):
            moved = step(direction, 2, mode="Field", area=name)
            if (moved["x"], moved["z"]) != (state["x"], state["z"]):
                break
        else:
            previews.add(name)
        if name == "area103":
            # Walk off the threshold. The chest at (9, 10) grants one Life Shard even across reloads.
            step("down+left", 24, mode="Field", area=name)
            step("down", 23, mode="Field", area=name)
            step("confirm", mode="Field", banner="Found_1_Life_Shard")
            step("save")
            step("load", mode="Field", area=name)
            step("none", 160, banner="")
            step("confirm", mode="Field", banner="")
    print(
        f"{total} areas rendered, {total - len(previews)} moved, "
        f"{len(previews)} previews in {time.monotonic() - started:.2f}s: {sorted(previews)}"
    )
    # These USA-disc maps contain no ordinary walkable cells.
    assert previews == {
        f"area{index:03}" for index in (25, 30, 31, 89, 129, 149, 186, 189, 190)
    }


def sweep_chapters(step):
    """Check all disc checkpoint landings independently of story progression."""
    for _ in range(4):
        step("down")
    step(
        "confirm", mode="DevGym", all_skills=1, party=7, genes=18, masters=17, held=306
    )

    def chapters():
        step("menu", mode="Menu")
        step("up")
        return step("confirm", mode="Chapters", chapters=20)

    page = chapters()
    opened = 0
    pages = 0
    accessible = set()
    for overlay in range(20):
        if overlay:
            page = step("down", mode="Chapters", overlay=overlay)
        for sequence in range(int(page["sequences"])):
            if sequence:
                page = step("right", sequence=sequence)
            target = f"area{int(page['destination']):03}"
            state = step("confirm", area=target, chapter=overlay)
            assert state["mode"] in ("Field", "Dialogue", "Choice"), state
            opened += 1
            pages += state["mode"] in ("Dialogue", "Choice")
            accessible.add(overlay)
            closed = step("cancel")
            if closed["mode"] == "Menu":
                step("cancel", mode="Field")
            page = chapters()
    print(
        f"Opened {opened} checkpoints across {len(accessible)} overlays, {pages} with immediate dialogue or choice"
    )
    assert accessible == set(range(17)), accessible
    assert opened == 339 and pages > 0, (opened, pages)


def generate_webm_fixture(movie: Path) -> bool:
    if not shutil.which("ffmpeg"):
        return False
    probe = subprocess.run(
        ["ffmpeg", "-hide_banner", "-encoders"],
        capture_output=True,
        text=True,
        check=False,
    )
    if probe.returncode != 0:
        return False
    encoders = {
        parts[1]
        for line in probe.stdout.splitlines()
        if len(parts := line.split()) >= 2
        and len(parts[0]) == 6
        and parts[0][0] in "VAS"
        and parts[1] != "="
    }
    candidates = [
        ["libsvtav1", "-preset", "12"],
        ["libaom-av1", "-cpu-used", "8", "-usage", "realtime"],
    ]
    available = [codec for codec in candidates if codec[0] in encoders]
    if "libopus" not in encoders or not available:
        return False
    last_err = None
    for video_codec in available:
        cmd = [
            "ffmpeg",
            "-hide_banner",
            "-v",
            "error",
            "-y",
            "-f",
            "lavfi",
            "-i",
            "testsrc2=s=320x240:r=25",
            "-f",
            "lavfi",
            "-i",
            "sine=sample_rate=48000",
            "-t",
            "1",
            "-r",
            "25",
            "-s",
            "320x240",
            "-pix_fmt",
            "yuv420p",
            "-c:v",
            *video_codec,
            "-c:a",
            "libopus",
            "-ar",
            "48000",
            "-ac",
            "2",
            str(movie),
        ]
        try:
            subprocess.run(cmd, check=True)
            return True
        except subprocess.CalledProcessError as err:
            movie.unlink(missing_ok=True)
            last_err = err
    assert last_err is not None
    raise last_err


def main(
    executable: Path,
    output: Path,
    areas: bool = False,
    disc_movie: bool = False,
    chapters: bool = False,
):
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to exercise the client on a supplied disc.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"
        if areas or chapters:
            with client(executable, run, profile) as step:
                if chapters:
                    sweep_chapters(step)
                else:
                    sweep_areas(step, run)
            for path in run.glob("*.png"):
                path.replace(output / path.name)
            return 0
        with client(executable, run, profile) as step:
            initial = field(step, profile)
        for width, height in ((960, 720), (1920, 540), (540, 960)):
            size = f"{width}x{height}"
            with client(executable, run, profile, "--size", size) as step:
                step("down", mode="Title")
                state = step("confirm", mode="Field", area="area003", currency=1490)
                turned = step("next", shot=f"camera-{size}", mode="Field")
                assert (state["x"], state["z"]) == (turned["x"], turned["z"])
                data = (run / f"camera-{size}.png").read_bytes()
                assert struct.unpack_from(">II", data, 16) == (width, height)
        pack = shutil.copytree(
            Path(__file__).resolve().parents[1] / "packs/astral", run / "astral"
        )
        with client(executable, run, profile, "--mod", pack) as step:
            modded(step, pack, profile, initial)
        if disc_movie:
            with client(executable, run, profile, "--movie", "disc") as step:
                intro = step("none", 120, shot="disc-movie")
                assert int(intro["movie"]) > 0, intro
                step("cancel", playing_movie=1)
                step("confirm", playing_movie=1)
                step("menu", playing_movie=0, mode="Title")
            with client(executable, run, profile, "--movie", "disc") as step:
                step("none", 440, movie=220, playing_movie=1)
                step("none", movie=220, playing_movie=0, mode="Title")
        movie = run / "intro.webm"
        if generate_webm_fixture(movie):
            with client(executable, run, profile, "--movie", movie) as step:
                movie_frame = step("none", 10, shot="movie")
                assert int(movie_frame["movie"]) > 0
                step("cancel", mode="Title")
        captures = list(run.glob("*.png"))
        distinct = {}
        for path in captures:
            digest = check_capture(path)
            assert digest not in distinct, (path.name, distinct.get(digest))
            distinct[digest] = path.name
        assert {
            "title.png",
            "intro.png",
            "worker-dialogue.png",
            "field.png",
            "menu.png",
            "battle.png",
            "dev_gym.png",
            "boss.png",
            "fishing.png",
            "world-map.png",
            "chapters.png",
            "names.png",
            "well.png",
            "cards.png",
        } <= set(distinct.values())
        for path in captures:
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--areas", action="store_true", help="Run the full retail field sweep only"
    )
    mode.add_argument(
        "--chapters",
        action="store_true",
        help="Enter every verified scenario checkpoint",
    )
    parser.add_argument("--disc-movie", action="store_true")
    args = parser.parse_args()
    sys.exit(
        main(
            args.executable.resolve(),
            args.output.resolve(),
            args.areas,
            args.disc_movie,
            args.chapters,
        )
    )
