"""Play from the Cedar Woods cabin diary through McNeil, Farm party join, and return."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client
from dauna import advance, escape, train


def finish_battle(step):
    """Win an unrestricted field encounter using basic attacks."""
    state = step()
    for _ in range(120):
        if state["mode"] == "Field":
            return state
        assert state["mode"] == "Battle", state
        state = step("confirm")
    raise AssertionError(("Battle did not conclude", state))


def walk_to(step, tx, tz, *, fight_random=False, stop_on_dialogue=False):
    """Walk along cardinal world axes toward (tx, tz) at default diagonal camera yaw."""
    state = step()
    for _ in range(400):
        if state["mode"] == "Battle":
            assert fight_random, ("Unexpected battle", state)
            state = finish_battle(step)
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
            return state
        if abs(dx) >= abs(dz):
            key = "down+right" if dx > 0 else "up+left"
            dist = abs(dx)
        else:
            key = "down+left" if dz > 0 else "up+right"
            dist = abs(dz)
        frames = max(1, min(6, int(dist / 0.058)))
        state = step(key, frames)
    raise AssertionError(("Did not reach waypoint", (tx, tz), state))


def follow_waypoints(step, points, *, fight_random=False):
    state = step()
    for tx, tz in points:
        state = walk_to(step, tx, tz, fight_random=fight_random)
    return state


def drain_dialogue(step, *, expect_substrings=(), shot=""):
    """Advance dialogue pages until returning to Field and verify expected lines."""
    seen = []
    state = step()
    shot_taken = False
    for _ in range(240):
        if state["mode"] == "Dialogue":
            banner = state["banner"]
            if banner and (not seen or seen[-1] != banner):
                seen.append(banner)
            want_shot = shot if (shot and not shot_taken and banner) else ""
            if want_shot:
                shot_taken = True
            state = step("confirm", shot=want_shot)
            continue
        if state["mode"] == "Field" and state["scene"] == "0":
            break
        state = step("none")
    else:
        raise AssertionError(("Dialogue did not return to Field", state, seen))
    joined = " ".join(seen)
    for token in expect_substrings:
        assert token in joined, (token, seen)
    return state, seen


def save_cabin_diary(executable, run, profile):
    """Produce a genuine Cedar Woods cabin diary via the mine and train opening."""
    with client(executable, run, profile, "--size", "640x360", "--dev") as step:
        escape(step)
        train(step)
        # Re-save cleanly after train()'s load check so SaveDiary.dat is at the cabin.
        step("save", area="area010", party=1, appearance=9, held=0)


def check_house_guard_and_mcneil(step):
    """Load the cabin diary, verify both sides of the house guard, and reach the Farm."""
    step("down", mode="Title")
    step(
        "confirm",
        mode="Field",
        area="area010",
        chapter=1,
        scene=0,
        hp=20,
        party=1,
        appearance=9,
        held=0,
        banner="Diary_restored",
    )

    # Room 2 -> Room 1 -> Room 3
    walk_to(step, 79.5, 9.5)
    step("down+right", 2)
    step("confirm", area="area010", mode="Field")
    walk_to(step, 85.0, 41.5)
    step("down+left", 2)
    step("confirm", area="area010", mode="Field")

    # Walk around Room 3's partition wall to y=5.2 (outside Y in {6, 7}).
    follow_waypoints(step, [(112.5, 5.5), (109.5, 5.5), (109.5, 8.5), (105.0, 8.5), (105.0, 5.2)])
    north_pass = walk_to(step, 106.2, 5.2)
    assert float(north_pass["x"]) > 105.5 and north_pass["scene"] == "0", north_pass

    # Now approach X=105.5 with Y in {6, 7} and flag 28 clear: must block and warn.
    follow_waypoints(step, [(105.0, 5.2), (105.0, 6.5)])
    blocked = walk_to(step, 106.0, 6.5, stop_on_dialogue=True)
    assert blocked["mode"] == "Dialogue" and blocked["scene"] == "20", blocked
    assert float(blocked["x"]) < 105.5, blocked
    warned = step("none", 40, mode="Dialogue", scene=20, shot="house-warning")
    assert "storage_room" in warned["banner"], warned
    drain_dialogue(step)

    # Pressing Confirm at the doorway must still fire Scene_ShowHouseWarning, not warp.
    step("down+right", 1)
    still_blocked = step("confirm", mode="Dialogue", scene=20)
    assert float(still_blocked["x"]) < 105.5, still_blocked
    drain_dialogue(step, expect_substrings=("storage_room",))

    # Leave Room 3 -> Room 1 -> cabin exterior.
    follow_waypoints(step, [(105.0, 8.5), (109.5, 8.5), (109.5, 5.5), (112.5, 4.5)])
    step("up+right", 2)
    step("confirm", area="area010", mode="Field")
    walk_to(step, 88.5, 37.0)
    step("down+right", 2)
    step("confirm", area="area010", mode="Field")

    # Cross the 0x20 split-layer bridge at (35, 17) to the east exit of AREA010.
    follow_waypoints(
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
            (55.2, 32.0),
        ],
    )
    step("down+right", 2)
    step("confirm", mode="Dialogue")
    drain_dialogue(step, expect_substrings=("Hey_kid",))

    # Exit AREA010 -> AREA008 (Cedar Woods Bunyan) -> AREA033 (Yraall World Map).
    walk_to(step, 58.5, 33.5)
    step("down+right", 2)
    step("confirm", area="area008", mode="Field")

    follow_waypoints(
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
            (56.5, 37.5),
        ],
    )
    step("down+right", 2)
    step("confirm", area="area033", mode="Field")

    # Walk across Yraall World Map into McNeil Village (AREA007).
    follow_waypoints(step, [(32.5, 27.5), (32.5, 28.5), (37.5, 28.5), (37.5, 30.5), (38.8, 30.5)])
    step("down+right", 2)
    step("confirm", area="area007")

    # Scene_RunMcneilArrival starts automatically on entering AREA007.
    advance(step, area="area007", mode="Dialogue", scene=11)
    drain_dialogue(
        step,
        expect_substrings=("Out_of_my_house", "Ha_ha_ha", "equipment"),
        shot="mcneil-arrival",
    )

    # Test McNeil exit guard (flag 27 clear): trying to leave west blocks with MSG_SCENA01_032.
    step("up+left", 2)
    mcneil_block = step("confirm", mode="Dialogue", scene=11)
    assert mcneil_block["area"] == "area007", mcneil_block
    step("none", 40, mode="Dialogue", scene=11, shot="mcneil-guard")
    drain_dialogue(step, expect_substrings=("Where_do_you_think",))

    # Walk to Teepo at (27, 24) and trigger Scene_DepartToFarm -> AREA014.
    follow_waypoints(step, [(25.5, 20.5), (25.5, 22.5), (26.2, 22.5), (26.2, 24.0)])
    step("down+right", 2)
    step("confirm", mode="Dialogue")
    # Advance through Teepo's prompt, departure lines, warp to AREA014, and Farm dialogue.
    farm_seen = []
    state = step()
    farm_shot = False
    for _ in range(320):
        if state["mode"] == "Dialogue":
            if state["banner"]:
                farm_seen.append(state["banner"])
            want = ""
            if state["area"] == "area014" and not farm_shot and state["banner"]:
                want = "farm-party"
                farm_shot = True
                assert state["party"] == "3", state
                assert "appearance" not in state, state
            state = step("confirm", shot=want)
            continue
        if state["area"] == "area014" and state["mode"] == "Field" and state["scene"] == "0":
            break
        state = step("none")
    else:
        raise AssertionError(("Did not finish Farm transition", state, farm_seen))

    joined = " ".join(farm_seen)
    for token in ("You_just_wait", "Scram", "That_was_close", "Yraall_Road"):
        assert token in joined, (token, farm_seen)
    assert state["party"] == "3" and "appearance" not in state, state
    step("save", saves=1, area="area014", party=3)


def reload_farm_and_return_to_storage(step):
    """Reload the Farm diary in a fresh process, return to AREA010, and pass the guard."""
    step("down", mode="Title")
    restored = step(
        "confirm",
        mode="Field",
        area="area014",
        chapter=1,
        scene=0,
        party=3,
        banner="Diary_restored",
    )
    assert "appearance" not in restored, restored

    # Exit AREA014 -> AREA007 -> AREA033 (west exit is now unguarded with flag 27 set).
    walk_to(step, 2.2, 31.5)
    step("up+left", 2)
    step("confirm", area="area007", mode="Field")
    follow_waypoints(step, [(13.5, 24.5), (13.5, 21.5), (2.2, 20.5)])
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")

    # Cross AREA033 -> AREA008 -> AREA010 (handling any unrestricted encounters on the way).
    follow_waypoints(step, [(35.5, 30.5), (35.5, 28.5), (32.5, 28.5), (32.5, 27.5), (31.8, 27.5)])
    step("up+left", 2)
    step("confirm", area="area008", mode="Field")

    follow_waypoints(
        step,
        [
            (34.5, 37.0),
            (34.5, 32.5),
            (21.5, 32.5),
            (21.5, 28.5),
            (20.5, 28.5),
            (20.5, 22.5),
            (11.5, 22.5),
            (11.5, 38.5),
            (10.5, 38.5),
            (10.5, 40.5),
            (2.5, 40.5),
            (2.5, 48.5),
        ],
        fight_random=True,
    )
    step("up+left", 2)
    step("confirm", area="area010", mode="Field")

    # Villager at (56, 32) now reflects flag 28 set.
    walk_to(step, 55.2, 32.0, fight_random=True)
    step("down+right", 2)
    step("confirm", mode="Dialogue")
    drain_dialogue(step, expect_substrings=("Hey_you_punks",))

    # Return across the bridge -> cabin front door -> Room 1 -> Room 3.
    follow_waypoints(
        step,
        [
            (47.5, 32.5),
            (47.5, 25.5),
            (40.5, 25.5),
            (40.5, 17.5),
            (25.5, 17.5),
            (25.5, 11.5),
            (22.5, 11.5),
            (22.5, 19.5),
            (7.5, 19.5),
            (7.5, 10.5),
            (16.5, 10.5),
            (16.5, 13.5),
        ],
        fight_random=True,
    )
    step("down+left", 2)
    step("confirm", area="area010", mode="Field")
    walk_to(step, 85.0, 41.5)
    step("down+left", 2)
    step("confirm", area="area010", mode="Field")

    # With flag 28 set, X=105.5 at Y=6.5 no longer blocks or triggers Scene_ShowHouseWarning.
    follow_waypoints(step, [(112.5, 5.5), (109.5, 5.5), (109.5, 8.5), (105.0, 8.5), (105.0, 6.5)])
    passed = walk_to(step, 105.8, 6.5)
    assert passed["mode"] == "Field" and passed["scene"] == "0" and float(passed["x"]) > 105.5, passed
    step("down+right", 2)
    storage = step("confirm", area="area010", mode="Field", shot="storage-room")
    assert float(storage["x"]) >= 110.0 and float(storage["z"]) >= 26.0, storage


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
        # Remove dauna captures from temp so only cedar_woods captures are verified and copied.
        for old in run.glob("*.png"):
            old.unlink()
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            check_house_guard_and_mcneil(step)
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            reload_farm_and_return_to_storage(step)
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
