"""Play from the post-Bunyan diary through Mt. Glaus, Nue Cave, Cabin Morning, and McNeil into SCENA02."""

import argparse
import os
import tempfile
from pathlib import Path

from bunyan_raid import play_yraall_and_bunyan_raid
from cedar_woods import (
    check_house_guard_and_mcneil,
    drain_dialogue,
    finish_battle,
    follow_waypoints,
    save_cabin_diary,
    walk_to,
)
from client_playthrough import check_capture, client


def rest_at_camp(step):
    """Use the normal Menu -> Camp -> Rest by the fire flow to recover HP/AP."""
    step("menu", mode="Menu")
    for _ in range(7):
        step("down")
    step("confirm", mode="Camp")
    step("confirm", mode="Camp")
    step("cancel", mode="Menu")
    return step("cancel", mode="Field")


def buy_herbs(step, count=8):
    """Buy Healing Herbs with earned Zenny via Menu -> Shop."""
    step("menu", mode="Menu")
    for _ in range(5):
        step("down")
    step("confirm", mode="Shop")
    for _ in range(count):
        step("confirm", mode="Shop")
    step("cancel", mode="Menu")
    return step("cancel", mode="Field")


def _battle_done(banner):
    return banner in ("Escaped", "Defeat") or banner.startswith("Victory") or banner.endswith("_fled")


def escape_random(step):
    """Escape a random encounter using the normal Battle Escape command (index 7)."""
    state = step()
    for _ in range(120):
        if state["mode"] == "Field":
            return state
        assert state["mode"] == "Battle", state
        banner = state["banner"]
        assert banner != "Defeat", ("Party wiped during random encounter", state)
        if _battle_done(banner):
            state = step("confirm")
        else:
            step("cancel")
            state = step("confirm")
    raise AssertionError(("Battle did not conclude", state))


def fight_boss(step):
    """Fight a scripted boss battle, using Healing Herbs whenever leader HP dips low."""
    state = step()
    for _ in range(300):
        if state["mode"] != "Battle":
            return state
        banner = state["banner"]
        assert banner != "Defeat", ("Party wiped during boss battle", state)
        if _battle_done(banner):
            state = step("confirm")
        elif banner in ("Already_at_full_HP", "No_Herbs_left"):
            for _ in range(3):
                step("down")
            state = step("confirm")
        elif int(state.get("hp", "99")) < 22 and int(state["held"]) > 0:
            for _ in range(5):
                step("down")
            state = step("confirm")
        else:
            state = step("confirm")
    raise AssertionError(("Boss battle did not conclude", state))


def walk_safe(step, points, *, stop_on_dialogue=False):
    """Walk waypoints, escaping random encounters cleanly and resting at camp if HP is low."""
    state = step()
    for tx, tz in points:
        for _ in range(400):
            if state["mode"] == "Battle":
                state = escape_random(step)
                if state["mode"] == "Field" and int(state["hp"]) < 20:
                    state = rest_at_camp(step)
                continue
            if state["mode"] == "Dialogue":
                if stop_on_dialogue:
                    return state
                raise AssertionError(("Unexpected dialogue", state))
            assert state["mode"] == "Field", state
            x = float(state["x"])
            z = float(state["z"])
            dx = tx - x
            dz = tz - z
            if abs(dx) <= 0.25 and abs(dz) <= 0.25:
                break
            if abs(dx) >= abs(dz):
                key = "down+right" if dx > 0 else "up+left"
                dist = abs(dx)
            else:
                key = "down+left" if dz > 0 else "up+right"
                dist = abs(dz)
            frames = max(1, min(6, int(dist / 0.058)))
            state = step(key, frames)
        else:
            raise AssertionError(("Did not reach waypoint", (tx, tz), state))
    return state


def drain_with_battle(step, *, expect_substrings=(), shot="", expect_battle=False):
    """Advance dialogue and any scripted boss battle until returning to Field scene 0."""
    seen = []
    fought = False
    shot_taken = False
    state = step()
    for _ in range(420):
        if state["mode"] == "Battle":
            fought = True
            want_shot = shot if (shot and not shot_taken) else ""
            if want_shot:
                shot_taken = True
                state = step("none", shot=want_shot)
            state = fight_boss(step)
            continue
        if state["mode"] == "Dialogue":
            banner = state["banner"]
            if banner and (not seen or seen[-1] != banner):
                seen.append(banner)
            want_shot = shot if (shot and not shot_taken and not expect_battle and banner) else ""
            if want_shot:
                shot_taken = True
            state = step("confirm", shot=want_shot)
            continue
        if state["mode"] == "Choice":
            state = step("confirm")
            continue
        if state["mode"] == "Field" and state["scene"] == "0":
            break
        state = step("none")
    else:
        raise AssertionError(("Script did not return to Field", state, seen))
    if expect_battle:
        assert fought, ("Expected scripted boss battle", state, seen)
    joined = " ".join(seen)
    for token in expect_substrings:
        assert token in joined, (token, seen)
    return state, seen


def drain_to_choice(step, *, expect_substrings=()):
    """Advance dialogue until reaching a Choice prompt."""
    seen = []
    state = step()
    for _ in range(120):
        if state["mode"] == "Choice":
            break
        if state["mode"] == "Dialogue":
            banner = state["banner"]
            if banner and (not seen or seen[-1] != banner):
                seen.append(banner)
            state = step("confirm")
            continue
        state = step("none")
    else:
        raise AssertionError(("Did not reach Choice prompt", state, seen))
    joined = " ".join(seen)
    for token in expect_substrings:
        assert token in joined, (token, seen)
    return state, seen


def play_mt_glaus_to_scena02(step):
    """Reload post-Bunyan diary, defeat Nue twice, complete McNeil/Farm heist prep, and enter SCENA02."""
    step("down", mode="Title")
    step(
        "confirm",
        mode="Field",
        area="area008",
        chapter=1,
        scene=0,
        party=2,
        banner="Diary_restored",
    )

    # Rest at Camp and buy Healing Herbs with earned Zenny before climbing Mt. Glaus.
    rest_at_camp(step)
    buy_herbs(step, 8)

    # Exit AREA008 north -> AREA033 -> AREA096 (Before Mt. Glaus, sets flag 24) -> AREA033 -> AREA023 (Mt. Glaus).
    walk_safe(
        step,
        [
            (47.5, 17.5),
            (47.5, 16.5),
            (46.5, 16.5),
            (46.5, 14.5),
            (45.5, 14.5),
            (45.5, 12.5),
            (44.5, 12.5),
            (44.5, 10.5),
            (24.5, 10.5),
            (24.0, 2.2),
        ],
    )
    step("up+right", 2)
    step("confirm", area="area033", mode="Field")

    walk_to(step, 22.8, 20.5, fight_random=True)
    step("up+left", 2)
    step("confirm", area="area096", mode="Field")

    walk_safe(
        step,
        [
            (59.5, 80.0),
            (59.5, 58.5),
            (66.5, 58.5),
            (66.5, 44.5),
            (60.5, 44.5),
            (60.5, 43.5),
            (38.5, 43.5),
            (38.5, 42.5),
            (37.5, 42.5),
            (37.5, 40.5),
            (31.5, 40.5),
            (31.5, 39.5),
            (18.5, 39.5),
            (18.5, 28.5),
            (17.5, 28.5),
            (17.5, 24.5),
            (16.5, 24.5),
            (16.5, 21.5),
            (13.5, 21.5),
            (13.5, 20.5),
            (2.2, 20.5),
            (2.2, 18.0),
        ],
    )
    # Crossing x=1.5 sets SCENA01 flag 24 via Scene_StartPositionEvent before exiting to AREA033.
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")

    follow_waypoints(step, [(18.5, 18.5), (18.5, 21.0)], fight_random=True)
    step("down+left", 2)
    step("confirm", area="area023", mode="Field")

    # Climb Mt. Glaus to (27, 35) -> sunset cutscene + Party_JoinRei (party 2->3) + cabin night + heal.
    walk_safe(
        step,
        [
            (28.5, 65.5),
            (28.5, 64.5),
            (15.5, 64.5),
            (15.5, 57.5),
            (20.5, 57.5),
            (20.5, 56.5),
            (26.5, 56.5),
            (26.5, 54.5),
            (27.5, 54.5),
        ],
    )
    sunset = walk_safe(step, [(27.5, 35.0)], stop_on_dialogue=True)
    assert sunset["mode"] == "Dialogue" and sunset["scene"] == "8", sunset
    cabin, _ = drain_dialogue(step, expect_substrings=("getting_dark",), shot="mt-glaus-cabin")
    assert cabin["area"] == "area023" and int(cabin["party"]) == 3 and float(cabin["x"]) >= 70.0, cabin

    # Exit Mt. Glaus cabin -> scripted Nue boss battle (enc=2) -> sets flag 10.
    walk_to(step, 73.0, 11.5)
    step("down+left", 2)
    step("confirm")
    after_nue1, _ = drain_with_battle(
        step,
        expect_battle=True,
        shot="nue-mt-glaus",
    )
    assert after_nue1["area"] == "area023" and after_nue1["scene"] == "0" and int(after_nue1["party"]) == 3, after_nue1

    # Climb to Nue Cave entrance at (9, 8) -> enters AREA022 (sets flag 11, plays msg 1 blood trail).
    walk_safe(
        step,
        [(27.5, 24.5), (27.5, 14.5), (25.5, 14.5), (25.5, 11.5), (9.0, 11.5), (9.0, 8.2)],
    )
    step("up+right", 2)
    step("confirm", area="area022")
    drain_dialogue(step, expect_substrings=("trail_of_blood",))

    # Walk to room 2 (6, 20 -> 81, 31) -> blood trail ends at (92, 13) (flag 12).
    walk_safe(
        step,
        [(23.5, 76.0), (23.5, 32.5), (7.5, 32.5), (7.5, 30.5), (6.0, 30.5), (6.0, 20.2)],
    )
    step("up+right", 2)
    step("confirm", area="area022", mode="Field")

    walk_safe(
        step,
        [
            (82.5, 31.0),
            (82.5, 29.5),
            (83.5, 29.5),
            (83.5, 27.5),
            (89.5, 27.5),
            (89.5, 26.5),
            (91.5, 26.5),
            (91.5, 25.5),
            (92.5, 25.5),
        ],
    )
    blood_end = walk_safe(step, [(92.5, 13.5)], stop_on_dialogue=True)
    assert blood_end["mode"] == "Dialogue" and blood_end["scene"] == "9", blood_end
    drain_dialogue(step, expect_substrings=("blood_trail",))

    # Exit room 2 -> Scene_StartPositionEvent sets flag 13 + warps to (5.5, 20.0) + waterfall theory.
    walk_safe(
        step,
        [
            (92.5, 25.5),
            (91.5, 25.5),
            (91.5, 26.5),
            (89.5, 26.5),
            (89.5, 27.5),
            (83.5, 27.5),
            (83.5, 29.5),
            (82.0, 29.5),
            (82.0, 31.2),
        ],
    )
    step("down+left", 2)
    step("confirm")
    drain_dialogue(step, expect_substrings=("figured_it_out",))

    # Walk around to room 1 entrance (4, 7) -> Scene_StartPositionEvent sets flag 15 + warps to (69, 11.5).
    walk_safe(
        step,
        [
            (6.5, 20.5),
            (6.5, 23.5),
            (7.5, 23.5),
            (7.5, 27.5),
            (8.5, 27.5),
            (8.5, 28.5),
            (22.5, 28.5),
            (22.5, 11.5),
            (11.5, 11.5),
            (11.5, 10.5),
            (6.5, 10.5),
            (6.5, 9.5),
            (4.2, 9.5),
            (4.2, 7.5),
        ],
    )
    step("up+left", 2)
    step("confirm")
    room1, _ = drain_dialogue(step)
    assert room1["area"] == "area022" and 60.0 <= float(room1["x"]) <= 72.0, room1

    # Walk west across x=61.0 -> waterfall dive choice (Yes -> sets flag 16, lands room 4 (61, 71)).
    walk_safe(step, [(62.0, 10.5)])
    dive = walk_safe(step, [(60.5, 10.5)], stop_on_dialogue=True)
    assert dive["mode"] == "Dialogue" and dive["scene"] == "9", dive
    drain_to_choice(step, expect_substrings=("dive",))
    step("confirm")
    room4, _ = drain_dialogue(step)
    assert room4["area"] == "area022" and float(room4["z"]) >= 65.0, room4

    # Walk north to Nue Cave boss (62, 42) -> scripted Nue battle (enc=3) -> sets flag 18.
    rest_at_camp(step)
    walk_safe(step, [(62.5, 70.5)])
    nue2_trig = walk_safe(step, [(62.5, 42.0)], stop_on_dialogue=True)
    assert nue2_trig["mode"] == "Dialogue" and nue2_trig["scene"] == "9", nue2_trig
    after_nue2, _ = drain_with_battle(
        step,
        expect_substrings=("worn_out",),
        expect_battle=True,
        shot="nue-cave-boss",
    )
    assert after_nue2["area"] == "area022" and after_nue2["scene"] == "0", after_nue2

    # Walk south to waterfall exit (62.5, 72.2) -> jump Yes -> AREA023 -> AREA005 Cabin Morning (Scene 12)!
    exit_trig = walk_safe(step, [(62.5, 72.4)], stop_on_dialogue=True)
    assert exit_trig["mode"] == "Dialogue" and exit_trig["scene"] == "10", exit_trig
    drain_to_choice(step, expect_substrings=("current",))
    step("confirm")
    morning, _ = drain_dialogue(step, shot="cabin-morning")
    assert morning["area"] == "area005" and morning["scene"] == "0", morning

    # Walk AREA005 -> AREA003 -> AREA016 -> AREA000 (McNeil Village post-Nue arrival, Scene 13).
    walk_safe(
        step,
        [
            (16.5, 10.5),
            (7.5, 10.5),
            (7.5, 19.5),
            (22.5, 19.5),
            (22.5, 11.5),
            (25.5, 11.5),
            (25.5, 17.5),
            (40.5, 17.5),
            (40.5, 25.5),
            (47.5, 25.5),
            (47.5, 32.5),
            (58.5, 32.5),
            (58.5, 33.5),
        ],
    )
    step("down+right", 2)
    step("confirm", area="area003", mode="Field")

    walk_safe(
        step,
        [
            (12.5, 48.5),
            (12.5, 29.5),
            (15.5, 29.5),
            (15.5, 22.5),
            (31.5, 22.5),
            (31.5, 23.5),
            (42.5, 23.5),
            (42.5, 26.5),
            (44.5, 26.5),
            (44.5, 28.5),
            (45.5, 28.5),
            (45.5, 29.5),
            (47.5, 29.5),
            (47.5, 30.5),
            (48.5, 30.5),
            (48.5, 34.5),
            (49.5, 34.5),
            (49.5, 36.5),
            (56.5, 36.5),
            (56.5, 37.5),
        ],
    )
    step("down+right", 2)
    step("confirm", area="area016", mode="Field")

    follow_waypoints(step, [(32.5, 27.5), (32.5, 28.5), (37.5, 28.5), (37.5, 30.5), (39.0, 30.5)], fight_random=True)
    step("down+right", 2)
    step("confirm", area="area000")
    after_village, _ = drain_dialogue(step)
    assert after_village["area"] == "area000" and after_village["scene"] == "0", after_village

    # Talk to Loki at (26, 22) -> act=6 -> sets flag 60 (0x023c), then walk east to AREA013 (Farm).
    follow_waypoints(step, [(25.5, 19.5), (25.5, 22.5), (26.0, 22.8)])
    step("up+right", 2)
    step("confirm")
    drain_dialogue(step)

    follow_waypoints(step, [(26.0, 23.5), (38.5, 23.5), (38.5, 25.0)])
    step("down+right", 2)
    step("confirm", area="area013", mode="Field")

    # Enter Farm house (65, 30.5 -> room 1) -> Scene_RunManorDeparture (Scene 14) -> SCENA02 (chapter 2)!
    walk_to(step, 65.0, 31.2, fight_random=True)
    step("up+right", 2)
    step("confirm")
    manor, _ = drain_dialogue(
        step,
        expect_substrings=("Mr._McNeil", "That_night", "It's_night"),
        shot="scena02-manor",
    )
    assert manor["area"] == "area015" and manor["chapter"] == "2" and manor["scene"] == "0", manor
    assert int(manor["party"]) == 3, manor
    step("save", area="area015", chapter=2, party=3)


def verify_scena02_reload(step):
    """Reload the Chapter 2 McNeil Manor diary in a fresh process."""
    step("down", mode="Title")
    step(
        "confirm",
        mode="Field",
        area="area015",
        chapter=2,
        scene=0,
        party=3,
        banner="Diary_restored",
    )


def main(executable, output):
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to exercise the client on a supplied disc.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"
        save_cabin_diary(executable, run, profile)
        with client(executable, run, profile, "--size", "640x360") as step:
            check_house_guard_and_mcneil(step)
        with client(executable, run, profile, "--size", "640x360") as step:
            play_yraall_and_bunyan_raid(step)
        for old in run.glob("*.png"):
            old.unlink()
        with client(executable, run, profile, "--size", "640x360") as step:
            play_mt_glaus_to_scena02(step)
        with client(executable, run, profile, "--size", "640x360") as step:
            verify_scena02_reload(step)
        captures = sorted(run.glob("*.png"))
        assert len(captures) == 5, [p.name for p in captures]
        assert len({check_capture(path, terrain=True) for path in captures}) == len(captures)
        for path in captures:
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable.resolve(), args.output.resolve()))
