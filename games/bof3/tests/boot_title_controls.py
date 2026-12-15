"""Priority 07 E2E: Cold launch, Start skip, input edge/hold/repeat, settings, naming, and diary resume."""

from pathlib import Path
import os
import sys
import tempfile

from client_playthrough import check_capture, client


def main(executable: Path, output: Path) -> int:
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to run the boot, title, and controls test.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        # 1. Cold launch with disc opening movie: non-Start buttons must NOT skip; Start (menu) skips to Title.
        with client(executable, run, profile, "--movie", "disc") as step:
            intro = step("none", 60, shot="01-opening-movie", playing_movie=1)
            assert int(intro["movie"]) > 0, intro
            step("cancel", playing_movie=1)
            step("confirm", playing_movie=1)
            step("down", playing_movie=1)
            step("menu", playing_movie=0, mode="Title", cursor=0, shot="02-title-after-skip")

        # 2. Natural completion of CAPCOM30.STR at frame 220 (0xdc) returns to Title without input.
        with client(executable, run, profile, "--movie", "disc") as step:
            step("none", 440, movie=220, playing_movie=1)
            step("none", movie=220, playing_movie=0, mode="Title", cursor=0)

        # 3. Title input edge, hold, repeat, release, missing Load Diary, Settings cancel/repeat/commit, and New Game.
        with client(executable, run, profile) as step:
            step("none", mode="Title", cursor=0)
            # Single edge press moves cursor 0 -> 1.
            step("down", 1, mode="Title", cursor=1)
            # Load Diary on empty profile must fail cleanly and remain on Title without fabricating a save.
            missing = step("confirm", mode="Title", cursor=1)
            assert "Cannot_read_SaveDiary" in missing["banner"], missing

            # Release before hold test so held_mask clears.
            step("none", 1, mode="Title", cursor=1)
            # Hold down for 17 frames (< 18-tick initial delay): fires ONCE on edge (1 -> 2), zero repeats.
            step("down", 17, mode="Title", cursor=2)
            step("none", 1, mode="Title", cursor=2)
            # Hold down for 23 frames: fires on frame 0 (2->3), first repeat at frame 18 (3->4), second at 22 (4->5).
            step("down", 23, mode="Title", cursor=5)
            # Release stops immediately.
            step("none", 5, mode="Title", cursor=5)

            # Navigate up to Settings (cursor 2): 5 -> 4 -> 3 -> 2.
            step("up", 1, mode="Title", cursor=4)
            step("up", 1, mode="Title", cursor=3)
            step("up", 1, mode="Title", cursor=2)
            step("confirm", mode="Settings", cursor=0, editing=0, speed=1, shot="03-settings")

            # Edit Travel Speed (row 0), adjust draft, then Cancel: committed speed MUST stay 1.
            step("confirm", mode="Settings", editing=1, speed=1)
            step("right", 1, mode="Settings", editing=1, speed=1)
            step("right", 1, mode="Settings", editing=1, speed=1)
            step("cancel", mode="Settings", editing=0, speed=1)

            # Edit Travel Speed again using horizontal hold+repeat (19 frames = edge + frame-18 repeat -> +2 -> 3), then Confirm.
            step("confirm", mode="Settings", editing=1, speed=1)
            step("right", 19, mode="Settings", editing=1, speed=1)
            step("none", 1, mode="Settings", editing=1, speed=1)
            step("confirm", mode="Settings", editing=0, speed=3)

            # Cancel out of Settings back to Title, preserving speed=3.
            step("cancel", mode="Title", cursor=2, speed=3)

            # Navigate to New Game (cursor 0) and confirm cold retail campaign start in Dauna Mine (area004).
            step("up", 1, mode="Title", cursor=1)
            step("up", 1, mode="Title", cursor=0)
            started = step("confirm", area="area004", chapter=0, party=1, currency=0, speed=3)
            assert started["mode"] in ("Field", "Dialogue"), started

        # 4. Name Entry (cancel + horizontal repeat + commit), Save Diary, and fresh-process Load Diary resume.
        with client(executable, run, profile) as step:
            # Enter Developer Test Area from Title (cursor 4).
            for _ in range(4):
                step("down", 1, mode="Title")
            step("confirm", mode="DevGym", area="dev_gym")

            # Open Pause Menu -> Name Entry (2 steps up wraps from 0 -> 22 Chapters -> 21 Name Entry).
            step("menu", mode="Menu", cursor=0)
            step("up", 1, mode="Menu", cursor=22)
            step("up", 1, mode="Menu", cursor=21)
            step("confirm", mode="NameEntry", editing=0, banner="Ryu")

            # Begin editing Ryu, enter 'A', then Cancel: must revert to "Ryu".
            step("confirm", mode="NameEntry", editing=1, banner="Ryu")
            step("confirm", mode="NameEntry", editing=1, banner="A")
            step("cancel", mode="NameEntry", editing=0, banner="Ryu")

            # Begin editing again, use horizontal hold+repeat on Right (19 frames -> col 0 -> 1 -> 2 = 'C'),
            # then confirm 'C', move right to 'D', confirm 'D', go to Done and commit "CD".
            step("confirm", mode="NameEntry", editing=1, banner="Ryu")
            step("right", 19, mode="NameEntry", editing=1)
            step("none", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=1, banner="C")
            step("right", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=1, banner="CD", shot="04-name-entry")
            # Move up from row 0 wraps to action row (row 7), where col 3/2 = 1 (Erase);
            # move right 3 times: Erase(1) -> Clear(2) -> Reset(3) -> Done(4).
            step("up", 1, mode="NameEntry", editing=1)
            for _ in range(3):
                step("right", 1, mode="NameEntry", editing=1)
            step("confirm", mode="NameEntry", editing=0, banner="CD")

            # Back to Menu -> Field -> Save Diary.
            step("cancel", mode="Menu")
            step("cancel", mode="DevGym")
            step("save", mode="DevGym", saves=1)

        # 5. Fresh process: Title -> Load Diary -> resume dev_gym and verify renamed hero persisted.
        with client(executable, run, profile) as step:
            step("down", 1, mode="Title", cursor=1)
            step("confirm", mode="DevGym", area="dev_gym", shot="05-resumed-diary")
            step("menu", mode="Menu", cursor=0)
            step("up", 1, mode="Menu", cursor=22)
            step("up", 1, mode="Menu", cursor=21)
            step("confirm", mode="NameEntry", editing=0, banner="CD")

        captures = sorted(run.glob("*.png"))
        assert len(captures) == 5, captures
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
