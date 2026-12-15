"""Boot, title, controls, settings, naming, multi-slot diary, and Inn E2E suite."""

import os
import sys
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client
from rendering_media_parity import decode_rgba_png


def count_magenta_border_pixels(path: Path) -> int:
    """Count pixels matching the old stretched button-sprite magenta artifact RGB(189, 32, 90)."""
    width, height, rgba = decode_rgba_png(path)
    bpp = len(rgba) // (width * height)
    x0, x1 = int(width * 0.10), int(width * 0.90)
    y0, y1 = int(height * 0.055), int(height * 0.095)
    hits = 0
    for y in range(y0, y1):
        row = y * width * bpp
        for x in range(x0, x1):
            px = row + x * bpp
            r, g, b = rgba[px], rgba[px + 1], rgba[px + 2]
            if abs(r - 189) <= 10 and abs(g - 32) <= 10 and abs(b - 90) <= 10:
                hits += 1
    return hits


def main(executable: Path, output: Path) -> int:
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to run the boot, title, and controls test.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        # 1. Disc intro Start-skip, Title edge/hold/repeat, Settings & Controls persistence, and cold New Game.
        with client(executable, run, profile, "--dev", "--movie", "disc") as step:
            intro = step("none", 60, shot="01-opening-movie", playing_movie=1)
            assert int(intro["movie"]) > 0, intro
            step("cancel", playing_movie=1)
            step("confirm", playing_movie=1)
            step("down", playing_movie=1)
            step("menu", playing_movie=0, mode="Title", cursor=0, shot="02-title-after-skip")

            step(
                "none",
                mode="Title",
                cursor=0,
                speed=1,
                master_vol=100,
                text_speed=1,
                win_style=0,
                rumble=1,
            )
            step("down", 1, mode="Title", cursor=1)
            # Load Diary on an empty profile must fail cleanly without fabricating a save.
            missing = step("confirm", mode="Title", cursor=1)
            assert "Cannot_read_SaveDiary" in missing["banner"], missing

            # Retail repeat cadence: 17-frame hold fires once on edge; 23-frame hold adds repeats at ticks 18 and 22.
            step("none", 1, mode="Title", cursor=1)
            step("down", 17, mode="Title", cursor=2)
            step("none", 1, mode="Title", cursor=2)
            step("down", 23, mode="Title", cursor=5)
            step("none", 5, mode="Title", cursor=5)

            # Start (menu) activates Title rows identically to Confirm.
            step("up", 1, mode="Title", cursor=4)
            step("up", 1, mode="Title", cursor=3)
            step("up", 1, mode="Title", cursor=2)
            step("menu", mode="Settings", cursor=0, editing=0, speed=1, shot="03-settings")

            # Travel Speed: cancel discards draft edits; 19-frame horizontal repeat commits +2.
            step("confirm", mode="Settings", editing=1, speed=1)
            step("right", 1, mode="Settings", editing=1, speed=1)
            step("right", 1, mode="Settings", editing=1, speed=1)
            step("cancel", mode="Settings", editing=0, speed=1)
            step("confirm", mode="Settings", editing=1, speed=1)
            step("right", 19, mode="Settings", editing=1, speed=1)
            step("none", 1, mode="Settings", editing=1, speed=1)
            step("confirm", mode="Settings", editing=0, speed=3)

            # Extended settings rows: Master volume (row 3), Text speed (7), Window style (8), Rumble (9), Controls (10).
            for _ in range(3):
                step("down", 1, mode="Settings")
            step("confirm", mode="Settings", cursor=3, editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, master_vol=80)

            for _ in range(4):
                step("down", 1, mode="Settings")
            step("confirm", mode="Settings", cursor=7, editing=1)
            step("right", 1, mode="Settings", editing=1)
            step("right", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, text_speed=3)

            step("down", 1, mode="Settings", cursor=8)
            step("confirm", mode="Settings", editing=1)
            for _ in range(3):
                step("right", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, win_style=3, shot="01-settings-crimson")

            step("down", 1, mode="Settings", cursor=9)
            step("confirm", mode="Settings", editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, rumble=0)

            step("down", 1, mode="Settings", cursor=10)
            step("confirm", mode="Controls", cursor=0, rebinding=0, shot="02-controls")
            step("up", 1, mode="Controls")
            reset = step("confirm", mode="Controls")
            assert "reset" in reset["banner"].lower(), reset
            step("cancel", mode="Settings")
            step("cancel", mode="Title", cursor=2, speed=3)

            # Cold retail campaign start in Dauna Mine preserves committed settings.
            step("up", 1, mode="Title", cursor=1)
            step("up", 1, mode="Title", cursor=0)
            started = step("confirm", area="area004", chapter=0, party=1, currency=0, speed=3)
            assert started["mode"] in ("Field", "Dialogue"), started

        assert (profile / "settings.toml").is_file(), "settings.toml was not created"

        # 2. Natural completion of CAPCOM30.STR at frame 220 (0xdc) returns to Title without input.
        with client(executable, run, profile, "--dev", "--movie", "disc") as step:
            step("none", 440, movie=220, playing_movie=1)
            step("none", movie=220, playing_movie=0, mode="Title", cursor=0)

        # 3. Persisted settings, DevGym fade-in, Name Entry ("CD"), Port A/B multi-slot Save, and Inn rest/save/swap.
        with client(executable, run, profile, "--dev") as step:
            step(
                "none",
                mode="Title",
                cursor=0,
                speed=3,
                master_vol=80,
                text_speed=3,
                win_style=3,
                rumble=0,
            )
            step("down", 1, mode="Title", cursor=1)
            step("down", 1, mode="Title", cursor=2)
            step("confirm", mode="Settings", cursor=0)
            for _ in range(8):
                step("down", 1, mode="Settings")
            step("confirm", mode="Settings", cursor=8, editing=1)
            for _ in range(3):
                step("left", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, win_style=0)
            step("cancel", mode="Title", cursor=2)

            # DevGym entry runs a non-blocking fade-in that settles to 0.
            step("down", 1, mode="Title", cursor=3)
            step("down", 1, mode="Title", cursor=4)
            entered = step("confirm", mode="DevGym", area="dev_gym")
            assert int(entered["fade_alpha"]) > 0, entered
            step("none", 20, mode="DevGym", fade_alpha=0)

            # Name Entry: cancel reverts draft; horizontal repeat and Done commit "CD".
            step("menu", mode="Menu", cursor=0)
            step("up", 1, mode="Menu", cursor=22)
            step("up", 1, mode="Menu", cursor=21)
            step("confirm", mode="NameEntry", editing=0, banner="Ryu")

            step("confirm", mode="NameEntry", editing=1, banner="Ryu")
            step("confirm", mode="NameEntry", editing=1, banner="A")
            step("cancel", mode="NameEntry", editing=0, banner="Ryu")

            step("confirm", mode="NameEntry", editing=1, banner="Ryu")
            step("right", 19, mode="NameEntry", editing=1)
            step("none", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=1, banner="C")
            step("right", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=1, banner="CD", shot="04-name-entry")
            step("up", 1, mode="NameEntry", editing=1)
            for _ in range(7):
                step("right", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=0, banner="CD")
            step("cancel", mode="Menu", cursor=21)

            # Multi-slot Save (cursor 18): Port A slot 2 overwrite cancel/confirm and Port B slot 1 delete/re-save.
            for _ in range(3):
                step("up", 1, mode="Menu")
            step("confirm", mode="Save", port=1, slot=1, occupied=0)

            step("down", 1, mode="Save", port=1, slot=2, occupied=0)
            step("confirm", mode="Save", port=1, slot=2, occupied=1, saves=1)
            step("confirm", mode="Save", port=1, slot=2, confirm=1)
            step("cancel", mode="Save", port=1, slot=2, confirm=0)
            step("confirm", mode="Save", port=1, slot=2, confirm=1)
            step("confirm", mode="Save", port=1, slot=2, confirm=0, saves=2)

            step("right", 1, mode="Save", port=2, slot=2, occupied=0)
            step("up", 1, mode="Save", port=2, slot=1, occupied=0)
            step("confirm", mode="Save", port=2, slot=1, occupied=1, saves=3, shot="03-save-slots")
            step("battle", 1, mode="Save", port=2, slot=1, confirm=1)
            deleted = step("battle", 1, mode="Save", port=2, slot=1, occupied=0, confirm=0)
            assert "deleted" in deleted["banner"].lower(), deleted
            step("confirm", mode="Save", port=2, slot=1, occupied=1, saves=4)
            step("cancel", mode="Menu", cursor=18)

            # Inn (cursor 6): Rest fade-in, Save Diary shortcut, and Party Swap shortcut.
            for _ in range(11):
                step("down", 1, mode="Menu")
            step("confirm", mode="Inn")
            rested = step("confirm", mode="Inn", inn_rests=1, shot="04-inn-rest")
            assert int(rested["fade_alpha"]) > 0, rested
            step("none", 25, mode="Inn", fade_alpha=0)
            step("down", 1, mode="Inn")
            step("confirm", mode="Save")
            step("cancel", mode="Inn")
            step("down", 1, mode="Inn")
            step("confirm", mode="Party")
            step("cancel", mode="DevGym")

        # 4. Fresh process: Load Diary opens Port A/B UI, resumes Port A slot 2 with fade-in and renamed hero "CD".
        with client(executable, run, profile, "--dev") as step:
            step("down", 1, mode="Title", cursor=1)
            step("confirm", mode="Load", port=1, slot=1, occupied=0)
            step("down", 1, mode="Load", port=1, slot=2, occupied=1)
            resumed = step("confirm", mode="DevGym", area="dev_gym", shot="05-resumed-diary")
            assert int(resumed["fade_alpha"]) > 0, resumed
            step("menu", mode="Menu", cursor=0)
            step("up", 1, mode="Menu", cursor=22)
            step("up", 1, mode="Menu", cursor=21)
            step("confirm", mode="NameEntry", editing=0, banner="CD")

        # 5. Pure retail (no --dev) boot: Mural -> Logo -> Choices -> NameEntry -> Dauna Mine opening.
        retail_profile = run / "retail_profile"
        with client(executable, run, retail_profile, "--size", "640x480") as step:
            step("none", 90, mode="Title", title_phase=0, shot="06-retail-mural")
            step("menu", 1, mode="Title", title_phase=1)
            step("none", 40, mode="Title", title_phase=1, shot="07-retail-logo")
            step("menu", 1, mode="Title", title_phase=2, cursor=0, shot="08-retail-choices")
            step("confirm", 1, mode="NameEntry", editing=1, shot="09-retail-name-entry")
            started = step("menu", 1, area="area004", chapter=0, party=1, currency=0)
            assert started["mode"] in ("Field", "Dialogue"), started
            for _ in range(40):
                if started["mode"] == "Dialogue":
                    break
                started = step("none", 1)
            step("none", 20, shot="10-retail-dialogue")

        for name in ("01-settings-crimson.png", "03-save-slots.png"):
            hits = count_magenta_border_pixels(run / name)
            assert hits == 0, f"{name} still has {hits} stretched magenta border pixels"

        captures = sorted(run.glob("*.png"))
        assert len(captures) == 14, captures
        digests = set()
        for path in captures:
            digests.add(check_capture(path))
            path.replace(output / path.name)
        assert len(digests) == len(captures), "duplicate captures detected"
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(f"Usage: {sys.argv[0]} CLIENT OUTPUT_DIR")
    sys.exit(main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()))
