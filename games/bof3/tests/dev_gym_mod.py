"""Verify the opt-in mod-defined dev-gym area ('dev-gym', qasmoke-style sandbox) on a real retail disc."""

import argparse
import os
import tempfile
from pathlib import Path

from cedar_woods import walk_to
from client_playthrough import check_capture, client


def main(executable: Path, output: Path) -> int:
    if not __debug__:
        raise RuntimeError("This E2E test requires Python assertions")
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to run the mod-defined dev-gym E2E test.")
        return 77

    repo_root = Path(__file__).resolve().parents[3]
    mod_dir = repo_root / "mods" / "dev-gym"
    assert (mod_dir / "mod.toml").is_file(), mod_dir

    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        # 1. Direct CLI entry via --dev-gym loads the mod-defined dev-gym area with full sandbox kit.
        with client(executable, run, profile, "--dev-gym", "--size", "640x360") as step:
            start = step(
                "none",
                2,
                shot="01-dev-gym-spawn",
                mode="Field",
                area="dev-gym",
                party=7,
                genes=18,
                masters=17,
                mod_areas=1,
            )
            assert int(start["elev"]) == 0, start

            # 2. Climb UP the 0xB3 directional ladder at (7, 12) from lower floor (8.5, 12.5) to terrace (6.5, 12.5).
            walk_to(step, 8.3, 12.5)
            saw_climb_up = False
            state = None
            for _ in range(40):
                state = step("up+left", 2, mode="Field", area="dev-gym")
                if state.get("climbing") == "1":
                    saw_climb_up = True
                if float(state["x"]) < 7.0 and state.get("climbing") != "1":
                    break
            assert saw_climb_up, ("Expected 0xB3 ladder climb-up state", state)
            assert float(state["x"]) < 7.0 and int(state["elev"]) == 12, state
            step("none", 2, mode="Field", area="dev-gym", shot="02-terrace-top")

            # 3. Step onto the High Terrace spatial trigger (4..6, 11..13) -> banner + Stage 2 Luau event.
            trig = walk_to(step, 5.0, 12.0)
            assert int(trig["elev"]) == 12, trig

            # 4. Jump DOWN the 0x70 one-way ledge at (4.5, 10 -> 9) and verify walking back UP is blocked!
            walk_to(step, 4.5, 10.3)
            saw_jump = False
            for _ in range(24):
                ledge = step("up+right", 2, mode="Field", area="dev-gym")
                if ledge.get("jumping") == "1":
                    saw_jump = True
                if float(ledge["z"]) < 9.8 and ledge.get("jumping") != "1":
                    break
            assert saw_jump, ("Expected 0x70 ledge parabolic jump arc", ledge)
            assert float(ledge["z"]) < 10.0 and int(ledge["elev"]) == 0, ledge

            blocked = step("down+left", 24, mode="Field", area="dev-gym")
            assert float(blocked["z"]) < 10.0 and int(blocked["elev"]) == 0, (
                "Expected 0x70 one-way ledge to block walking back up",
                blocked,
            )

            # 5. Walk UP the 5-step walkable staircase (3.5, 21.5 -> 3.5, 15.0) and climb back DOWN the 0xB3 ladder.
            walk_to(step, 2.3, 10.0)
            walk_to(step, 2.3, 21.5)
            walk_to(step, 3.5, 21.5)
            for _ in range(80):
                stair = step("up+right", 2, mode="Field", area="dev-gym")
                if float(stair["z"]) < 15.3:
                    break
            assert float(stair["z"]) < 15.5 and int(stair["elev"]) == 12, stair

            walk_to(step, 6.2, 12.5)
            saw_climb_down = False
            for _ in range(40):
                state = step("down+right", 2, mode="Field", area="dev-gym")
                if state.get("climbing") == "1":
                    saw_climb_down = True
                if float(state["x"]) >= 8.0 and state.get("climbing") != "1":
                    break
            assert saw_climb_down, ("Expected 0xB3 ladder climb-down state", state)
            assert float(state["x"]) >= 8.0 and int(state["elev"]) == 0, state

            # 6. Interact with Sandbox Chest (+5000 Z), Shop, Inn, Master, Skill-Ink, Party & 18 Genes stations.
            walk_to(step, 18.6, 14.5)
            before_chest = step("down+right", 2, mode="Field", area="dev-gym")
            after_chest = step("confirm", mode="Field", area="dev-gym")
            assert int(after_chest["currency"]) == int(before_chest["currency"]) + 5000, (
                before_chest,
                after_chest,
            )

            walk_to(step, 20.6, 12.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            party_st = step("confirm", mode="Party", party=7, genes=18)
            assert int(party_st["genes"]) == 18, party_st
            step("cancel", mode="Field", area="dev-gym")

            walk_to(step, 20.6, 16.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Shop")
            step("cancel", mode="Field", area="dev-gym")

            walk_to(step, 23.6, 16.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Inn")
            step("cancel", mode="Field", area="dev-gym")

            walk_to(step, 20.6, 19.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Master")
            step("cancel", mode="Field", area="dev-gym")

            walk_to(step, 23.6, 19.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Skills")
            step("cancel", mode="Field", area="dev-gym")

            # 7. Interact with Normal Battle Spawner -> Enemy picker -> Battle -> Escape cleanly!
            walk_to(step, 23.6, 12.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Enemy")
            normal_battle = step("confirm", mode="Battle")
            assert int(normal_battle["enemy_art"]) > 0, normal_battle
            step("cancel", mode="Battle")
            step("confirm", mode="Battle", banner="Escaped")
            step("confirm", mode="Field", area="dev-gym")

            # 8. Interact with Wildcard Boss Spawner -> launches real Boss Battle (blocks escape, fight to Victory!).
            walk_to(step, 26.6, 12.5)
            step("down+right", 2, mode="Field", area="dev-gym")
            boss = step("confirm", mode="Battle", shot="03-wildcard-boss")
            assert int(boss["enemy_art"]) > 0 and int(boss["bosses"]) > 0, boss
            step("cancel", mode="Battle")
            step("confirm", mode="Battle", banner="Cannot_escape!")
            step("down", mode="Battle")  # Wrap back to Attack (cursor 0).
            won = boss
            for _ in range(40):
                won = step("confirm", mode="Battle")
                if "Victory" in won["banner"]:
                    break
            assert "Victory" in won["banner"], won
            step("confirm", mode="Field", area="dev-gym")

            # 9. Interact with Side-Activity Portals (Fishing, Shisu, Casino).
            walk_to(step, 11.5, 23.6)
            step("down+left", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Fishing")
            step("cancel", mode="Field", area="dev-gym")

            walk_to(step, 17.5, 23.6)
            step("down+left", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Minigame")
            step("cancel", mode="Minigame")
            step("cancel", mode="Field", area="dev-gym")

            # 10. Save diary inside dev-gym, then warp through the retail portal at (16.5, 7.0) into area000!
            step("save", mode="Field", area="dev-gym", saves=1)
            walk_to(step, 16.0, 11.0)
            walk_to(step, 16.0, 7.8)
            walk_to(step, 16.5, 7.8)
            step("up+right", 2, mode="Field", area="dev-gym")
            step("confirm", mode="Field", area="area000", shot="04-warped-retail-area000")

        # 11. Fresh process with --mod mods/dev-gym: enter via Mods menu, restore SaveDiary, and test Chapter Portal SCENA00!
        with client(executable, run, profile, "--mod", mod_dir, "--size", "640x360", "--dev") as step:
            step("none", 1, mode="Title")
            for _ in range(3):
                step("down", mode="Title")
            step("confirm", mode="Mods", shot="05-mod-menu")
            # Row 0 is "Enter Dev Sandbox Gym" -> launches directly into mod-defined dev-gym!
            step("confirm", mode="Field", area="dev-gym", party=7, genes=18)
            # Load SaveDiary saved earlier in dev-gym.
            step("load", mode="Field", area="dev-gym", banner="Diary_restored")
            # Walk to SCENA00 Chapter Portal at (3.5, 2.0) via open aisle (x=10) and verify instant chapter warp!
            walk_to(step, 10.0, 10.5)
            walk_to(step, 10.0, 6.0)
            walk_to(step, 3.5, 6.0)
            walk_to(step, 3.5, 2.8)
            step("up+right", 2, mode="Field", area="dev-gym")
            warped_ch = step("confirm", chapter=0)
            assert warped_ch["area"] != "dev-gym" and warped_ch["mode"] in ("Field", "Dialogue", "Choice"), warped_ch

        captures = sorted(run.glob("*.png"))
        assert len(captures) == 5, [p.name for p in captures]
        digests = set()
        for path in captures:
            terrain = path.stem in {"01-dev-gym-spawn", "02-terrace-top", "04-warped-retail-area000"}
            digests.add(check_capture(path, terrain=terrain))
            path.replace(output / path.name)
        assert len(digests) == len(captures), "duplicate captures detected"

    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable.resolve(), args.output.resolve()))
