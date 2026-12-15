"""Priority 09 E2E: Fishing, Fairy Village, Shisu, Desert of Death, Vinegar Well, Casino, and fresh-process persistence."""

from pathlib import Path
import os
import sys
import tempfile

from client_playthrough import check_capture, client


def main(executable: Path, output: Path) -> int:
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to run the side activities and settlements test.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        with client(executable, run, profile, "--dev") as step:
            # Enter Developer Test Area from Title (cursor 4).
            for _ in range(4):
                step("down", 1, mode="Title")
            start = step("confirm", mode="DevGym", area="dev_gym")
            assert int(start["fishing_catches"]) == 0, start
            assert int(start["village_days"]) == 0, start
            assert int(start["shisu_cleared"]) == 0, start
            assert int(start["desert_oasis"]) == 0, start

            # 1. Enter Fishing directly from a WorldMap fishing spot (Menu -> WorldMap -> spot -> Fishing).
            step("menu", mode="Menu", cursor=0)
            for _ in range(11):
                step("down", 1, mode="Menu")
            step("confirm", mode="WorldMap")
            step("left", mode="WorldMap", region=16)
            step("left", mode="WorldMap", spot=12)
            opened_fish = step("confirm", mode="Fishing")
            step("confirm", 10, mode="Fishing", shot="01-fishing-spot")
            catch = opened_fish
            for _ in range(12):
                catch = step("confirm", mode="Fishing")
                if "points" not in catch["banner"]:
                    catch = step("none", 25, mode="Fishing")
                if "points" in catch["banner"]:
                    break
            assert "points" in catch["banner"], catch
            assert int(catch["fishing_catches"]) >= 1, catch
            step("cancel", mode="Menu")

            # 2. Fairy Village: assign fairy job, advance 4 days to construct first room, persist via save_village.
            step("up", 1, mode="Menu")
            step("up", 1, mode="Menu")  # WorldMap(11) -> Minigame(10) -> Fairy Village(9)
            step("confirm", mode="FairyVillage")
            # Reassign Fairy 1 job via SelectToEdit.
            step("down", 1, mode="FairyVillage", editing=0)
            step("confirm", 1, mode="FairyVillage", editing=1)
            step("right", 1, mode="FairyVillage", editing=1)
            step("confirm", 1, mode="FairyVillage", editing=0)
            # Back to row 0 ("Advance one day") and advance 4 days to complete first room.
            step("up", 1, mode="FairyVillage")
            for _ in range(4):
                village = step("confirm", 1, mode="FairyVillage")
            assert int(village["village_days"]) >= 4, village
            assert int(village["village_rooms"]) >= 1, village
            step("none", 1, mode="FairyVillage", shot="02-fairy-village")
            step("cancel", mode="Menu")

            # 3. Shisu (Minigame row 0): Mackerel + 9 Shaly Seed + 2 Vinegar + 4 Horseradish + 2 Kneads -> Ocean Charts!
            step("down", 1, mode="Menu")  # Fairy Village(9) -> Minigame(10)
            step("confirm", mode="Minigame")
            step("confirm", mode="Minigame")  # Enter Shisu (row 0)
            step("confirm", mode="Minigame")  # Mackerel (sets topping size 9..16)
            step("down", 1, mode="Minigame")
            for _ in range(9):
                step("confirm", mode="Minigame")  # 9 Shaly Seeds
            step("down", 1, mode="Minigame")
            for _ in range(2):
                step("confirm", mode="Minigame")  # 2 Vinegar
            step("down", 1, mode="Minigame")
            for _ in range(4):
                step("confirm", mode="Minigame")  # 4 Horseradish
            step("down", 1, mode="Minigame")
            step("confirm", mode="Minigame")  # Knead 1
            step("confirm", mode="Minigame", shot="03-shisu-kneaded")  # Knead 2
            step("down", 1, mode="Minigame")
            served = step("confirm", mode="Minigame", shisu_cleared=1)
            assert "shisu" in served["banner"].lower() or "enjoys" in served["banner"].lower(), served
            step("cancel", mode="Minigame")

            # 4. Desert of Death (Minigame row 1): North x2 -> West x2 -> North x3 reaches Oasis (-2, 5)!
            step("down", 1, mode="Minigame")
            step("confirm", mode="Minigame")  # Enter Desert of Death
            step("confirm", mode="Minigame")  # North 1
            step("confirm", mode="Minigame")  # North 2 ("Evening Star is due west")
            step("down", 1, mode="Minigame")  # Evening Star / West
            step("confirm", mode="Minigame")  # West 1
            step("confirm", mode="Minigame")  # West 2 ("Evening Star has disappeared")
            step("up", 1, mode="Minigame")  # North Star / North
            step("confirm", mode="Minigame")  # North 3
            step("confirm", mode="Minigame")  # North 4
            oasis = step("confirm", mode="Minigame", desert_oasis=1, shot="04-desert-oasis")
            assert "oasis" in oasis["banner"].lower(), oasis
            step("cancel", mode="Minigame")

            # 5. Vinegar Well (Minigame row 3): lower to splash, rock L/R x4, pull up -> Received Vinegar!
            step("down", 1, mode="Minigame")
            step("down", 1, mode="Minigame")
            step("confirm", mode="Minigame")  # Enter Vinegar well
            bucket = None
            depth = 0
            for depth in range(1, 10):
                bucket = step("confirm", mode="Minigame")
                if "Splash" in bucket["banner"]:
                    break
            assert bucket is not None and "Splash" in bucket["banner"], bucket
            for key in ("left", "right", "left", "right"):
                bucket = step(key, mode="Minigame")
            assert "Full!" in bucket["banner"], bucket
            reward = bucket
            for _ in range(depth):
                reward = step("up", mode="Minigame")
            assert "Received" in reward["banner"] and "Vinegar" in reward["banner"], reward
            step("cancel", mode="Minigame")

            # 6. High & Low Casino (Minigame row 4): deal and collect stake cleanly.
            step("down", 1, mode="Minigame")
            step("confirm", mode="Minigame")
            step("down", 1, mode="Minigame")  # Deal
            step("confirm", mode="Minigame", shot="05-casino-high-low")
            step("down", 1, mode="Minigame")
            step("down", 1, mode="Minigame")  # Collect winnings
            collected = step("confirm", mode="Minigame")
            assert "Collected" in collected["banner"], collected
            step("cancel", mode="Minigame")
            step("cancel", mode="Menu")
            step("cancel", mode="DevGym")

            # Save Diary with all side activity completions and rewards.
            saved = step("save", mode="DevGym", saves=1, shisu_cleared=1, desert_oasis=1)
            expected_catches = int(saved["fishing_catches"])
            expected_days = int(saved["village_days"])
            expected_rooms = int(saved["village_rooms"])
            expected_held = int(saved["held"])
            assert expected_catches >= 1 and expected_days >= 4 and expected_rooms >= 1, saved

        # 7. Fresh process: reload SaveDiary and verify ALL side activity progress and rewards persisted!
        with client(executable, run, profile, "--dev") as step:
            step("down", 1, mode="Title", cursor=1)
            resumed = step(
                "confirm",
                mode="DevGym",
                area="dev_gym",
                fishing_catches=expected_catches,
                village_days=expected_days,
                village_rooms=expected_rooms,
                shisu_cleared=1,
                desert_oasis=1,
                held=expected_held,
            )
            assert int(resumed["fishing_catches"]) == expected_catches, resumed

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
