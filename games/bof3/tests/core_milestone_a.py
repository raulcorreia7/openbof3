"""Milestone A E2E: multi-slot Save/Load UI, settings persistence, controls, Inn save/swap, fades, and clean window chrome."""

import os
from pathlib import Path
import sys
import tempfile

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
        print("Set BOF3_DISC to run the Milestone A core interactive test.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        # 1. Start (menu) activates Title row, adjust extended Settings, visit Controls, persist settings.toml.
        with client(executable, run, profile) as step:
            step("none", mode="Title", cursor=0, master_vol=100, text_speed=1, win_style=0, rumble=1)
            step("down", 1, mode="Title", cursor=1)
            step("down", 1, mode="Title", cursor=2)
            # Start (menu) should activate on Title just like Confirm.
            step("menu", mode="Settings", cursor=0)

            # Row 3: Master volume (100 -> 80)
            for _ in range(3):
                step("down", 1, mode="Settings")
            step("confirm", mode="Settings", cursor=3, editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, master_vol=80)

            # Row 7: Text speed (1 -> 3)
            for _ in range(4):
                step("down", 1, mode="Settings")
            step("confirm", mode="Settings", cursor=7, editing=1)
            step("right", 1, mode="Settings", editing=1)
            step("right", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, text_speed=3)

            # Row 8: Window style (0 Classic -> 3 Crimson)
            step("down", 1, mode="Settings", cursor=8)
            step("confirm", mode="Settings", editing=1)
            for _ in range(3):
                step("right", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, win_style=3, shot="01-settings-crimson")

            # Row 9: Rumble (1 -> 0)
            step("down", 1, mode="Settings", cursor=9)
            step("confirm", mode="Settings", editing=1)
            step("left", 1, mode="Settings", editing=1)
            step("confirm", mode="Settings", editing=0, rumble=0)

            # Row 10: Controls -> wrap up to "Reset to defaults" -> trigger reset -> return.
            step("down", 1, mode="Settings", cursor=10)
            step("confirm", mode="Controls", cursor=0, rebinding=0, shot="02-controls")
            step("up", 1, mode="Controls")
            reset = step("confirm", mode="Controls")
            assert "reset" in reset["banner"].lower(), reset
            step("cancel", mode="Settings")
            step("cancel", mode="Title")

        assert (profile / "settings.toml").is_file(), "settings.toml was not created"

        # 2. Fresh process: verify Settings persisted, reset window style to Classic (0), test fade, Save/Load slots & Inn.
        with client(executable, run, profile) as step:
            step("none", mode="Title", master_vol=80, text_speed=3, win_style=3, rumble=0)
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

            # Enter DevGym (cursor 4) and verify non-blocking fade-in starts and settles to 0.
            step("down", 1, mode="Title", cursor=3)
            step("down", 1, mode="Title", cursor=4)
            entered = step("confirm", mode="DevGym", area="dev_gym")
            assert int(entered["fade_alpha"]) > 0, entered
            step("none", 20, mode="DevGym", fade_alpha=0)

            # Menu -> Save (cursor 18: 5x up from 0 wraps 0 -> 22 -> 21 -> 20 -> 19 -> 18).
            step("menu", mode="Menu", cursor=0)
            for _ in range(5):
                step("up", 1, mode="Menu")
            step("confirm", mode="Save", port=1, slot=1, occupied=0)

            # Save to Port A slot 2 + verify overwrite confirm cancel & confirm.
            step("down", 1, mode="Save", port=1, slot=2, occupied=0)
            step("confirm", mode="Save", port=1, slot=2, occupied=1, saves=1)
            step("confirm", mode="Save", port=1, slot=2, confirm=1)
            step("cancel", mode="Save", port=1, slot=2, confirm=0)
            step("confirm", mode="Save", port=1, slot=2, confirm=1)
            step("confirm", mode="Save", port=1, slot=2, confirm=0, saves=2)

            # Switch to Port B, save slot 1, capture, delete with double-press confirm, then re-save slot 1.
            step("right", 1, mode="Save", port=2, slot=2, occupied=0)
            step("up", 1, mode="Save", port=2, slot=1, occupied=0)
            step("confirm", mode="Save", port=2, slot=1, occupied=1, saves=3, shot="03-save-slots")
            step("battle", 1, mode="Save", port=2, slot=1, confirm=1)
            deleted = step("battle", 1, mode="Save", port=2, slot=1, occupied=0, confirm=0)
            assert "deleted" in deleted["banner"].lower(), deleted
            step("confirm", mode="Save", port=2, slot=1, occupied=1, saves=4)
            step("cancel", mode="Menu", cursor=18)

            # Navigate to Inn (cursor 6: (18 + 11) % 23 = 6), test Rest + fade + Save diary + Party swap.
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

        # 3. Fresh process: Title -> Load Diary detects extra slots and opens Port A/B Load UI; load slot 2.
        with client(executable, run, profile) as step:
            step("down", 1, mode="Title", cursor=1)
            step("confirm", mode="Load", port=1, slot=1, occupied=0)
            step("down", 1, mode="Load", port=1, slot=2, occupied=1)
            resumed = step("confirm", mode="DevGym", area="dev_gym")
            assert int(resumed["fade_alpha"]) > 0, resumed

        for name in ("01-settings-crimson.png", "03-save-slots.png"):
            hits = count_magenta_border_pixels(run / name)
            assert hits == 0, f"{name} still has {hits} stretched magenta border pixels"

        captures = sorted(run.glob("*.png"))
        assert len(captures) == 4, captures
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
