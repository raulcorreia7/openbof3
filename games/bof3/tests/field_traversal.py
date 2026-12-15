"""Verify Priority 02 field traversal on real disc areas: height cliffs, stairs, 0xB3 ladders, followers, personal actions, NPC, area links, and SaveDiary camera persistence."""

import argparse
import os
import tempfile
from pathlib import Path

from cedar_woods import (
    check_house_guard_and_mcneil,
    drain_dialogue,
    follow_waypoints,
    save_cabin_diary,
    walk_to,
)
from client_playthrough import check_capture, client
from mt_glaus_to_scena02 import escape_random, rest_at_camp, walk_safe


def face_and_confirm(step, direction, **expect):
    """Turn toward a warp/NPC, escaping if a random encounter triggers on the turn step, then confirm."""
    state = step(direction, 2)
    if state["mode"] == "Battle":
        escape_random(step)
        state = step(direction, 1)
    return step("confirm", **expect)


def traverse_field_and_save_camera(step):
    """Test area links, real 0xB3 ladder climb, height cliff blocking, leader switch, personal action, and camera save."""
    step("down", mode="Title")
    start = step(
        "confirm",
        mode="Field",
        area="area014",
        chapter=1,
        scene=0,
        party=3,
        banner="Diary_restored",
    )
    assert start["yaw_deg"] == "225", start

    # Exit AREA014 -> AREA007 -> AREA033 -> AREA008 -> AREA033 -> AREA096 -> AREA033 -> AREA023.
    walk_to(step, 2.2, 31.5)
    step("up+left", 2)
    step("confirm", area="area007", mode="Field")
    follow_waypoints(step, [(13.5, 24.5), (13.5, 21.5), (2.2, 20.5)])
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")

    # Talk to the Yraall World Map signpost/NPC at (35.5, 27.5) along the route to AREA008.
    walk_safe(step, [(35.5, 30.5), (35.5, 28.5)])
    npc = face_and_confirm(step, "up+right", area="area033", mode="Dialogue")
    assert npc["banner"], npc
    drain_dialogue(step, shot="yraall-npc")

    walk_safe(step, [(32.5, 28.5), (32.5, 27.5), (31.8, 27.5)])
    face_and_confirm(step, "up+left", area="area008", mode="Field")

    walk_safe(
        step,
        [
            (34.5, 37.0),
            (34.5, 32.5),
            (21.5, 32.5),
            (21.5, 28.5),
            (20.5, 28.5),
            (20.5, 22.5),
            (15.5, 22.5),
            (15.5, 19.5),
            (18.5, 19.5),
            (18.5, 13.5),
            (22.5, 13.5),
            (22.5, 12.5),
            (24.5, 12.5),
            (24.0, 2.2),
        ],
    )
    face_and_confirm(step, "up+right", area="area033", mode="Field")

    walk_safe(step, [(22.8, 20.5)])
    face_and_confirm(step, "up+left", area="area096", mode="Field")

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
    face_and_confirm(step, "up+left", area="area033", mode="Field")

    walk_safe(step, [(18.5, 18.5), (18.5, 21.0)])
    face_and_confirm(step, "down+left", area="area023", mode="Field")

    # Walk west along Mt. Glaus to the base of the real 0xB3 ladder at (27, 65) (elev=10).
    rest_at_camp(step)
    base = walk_safe(step, [(28.5, 65.5)])
    assert base["area"] == "area023" and int(base["elev"]) <= 12, base

    # Climb UP the real 0xB3 directional ladder at (27, 65) from elev=10 to elev=22 with 2 followers trailing.
    saw_climb = False
    state = base
    for _ in range(35):
        state = step("up+left", 2)
        if state["mode"] == "Battle":
            state = walk_safe(step, [(float(state["x"]), float(state["z"]))])
            continue
        if state.get("climbing") == "1":
            saw_climb = True
        if float(state["x"]) < 27.0 and state.get("climbing") != "1":
            break
    assert saw_climb, ("Expected ladder climbing state on AREA023 0xB3 ladder", state)
    assert float(state["x"]) < 27.0 and int(state["elev"]) >= 21, state
    step("none", 2, area="area023", mode="Field", shot="mt-glaus-ladder-top")

    # Stepping north off the 8-unit terrace drop (26,65) elev=22 -> (26,64) elev=14 is blocked by Area_IsStepTooHighAt.
    cliff = step("up+right", 16, area="area023", mode="Field")
    assert float(cliff["z"]) >= 65.0 and int(cliff["elev"]) >= 21, ("Expected terrace cliff block", cliff)

    # Climb back DOWN the same 0xB3 ladder from elev=22 back to elev=10.
    saw_descend = False
    for _ in range(35):
        state = step("down+right", 2)
        if state["mode"] == "Battle":
            state = walk_safe(step, [(float(state["x"]), float(state["z"]))])
            continue
        if state.get("climbing") == "1":
            saw_descend = True
        if float(state["x"]) >= 28.0 and state.get("climbing") != "1":
            break
    assert saw_descend, ("Expected ladder descent state on AREA023 0xB3 ladder", state)
    assert float(state["x"]) >= 28.0 and int(state["elev"]) <= 12, state

    # Switch party leader (Ryu -> Teepo) and use Teepo's Dash personal action, then cycle back to Ryu.
    step("leader", area="area023", mode="Field")
    before_dash = step("down+right", 2, area="area023", mode="Field")
    step("action", area="area023", mode="Field")
    after_dash = step("none", 18, area="area023", mode="Field")
    assert float(after_dash["x"]) > float(before_dash["x"]) + 0.5, (before_dash, after_dash)
    step("leader", area="area023", mode="Field")
    step("leader", area="area023", mode="Field")
    step("action", area="area023", mode="Field")

    # Orbit the camera 90 degrees and save SaveDiary v5.
    orbited = step("next", area="area023", mode="Field", shot="mt-glaus-orbited")
    assert orbited["yaw_deg"] == "135", orbited
    saved = step("save", area="area023", mode="Field")
    return float(saved["x"]), float(saved["z"]), int(saved["elev"]), saved["yaw_deg"]


def reload_and_return_to_npc(step, expected_x, expected_z, expected_elev, expected_yaw):
    """Reload SaveDiary v5 in a fresh process, verify camera & position, then return via area link to an NPC."""
    step("down", mode="Title")
    restored = step(
        "confirm",
        mode="Field",
        area="area023",
        chapter=1,
        scene=0,
        party=3,
        banner="Diary_restored",
    )
    assert abs(float(restored["x"]) - expected_x) < 0.02, (restored, expected_x)
    assert abs(float(restored["z"]) - expected_z) < 0.02, (restored, expected_z)
    assert int(restored["elev"]) == expected_elev, (restored, expected_elev)
    assert restored["yaw_deg"] == expected_yaw, (restored, expected_yaw)

    # Restore default camera yaw (225 deg) so standard diagonal walk helpers stay aligned.
    restored_cam = step("previous", area="area023", mode="Field")
    assert restored_cam["yaw_deg"] == "225", restored_cam

    # Follow the authored return path east out of Mt. Glaus -> AREA033 -> back into AREA096.
    walk_safe(step, [(74.5, 65.5)])
    face_and_confirm(step, "down+right", area="area033", mode="Field")

    walk_safe(step, [(18.5, 18.5), (20.2, 18.5)])
    face_and_confirm(step, "down+right", area="area096", mode="Field")

    # Exercise World Map Camp shortcut (F/action -> Camp -> Esc -> WorldMap) and Fairy Village landmark entry.
    step("menu", mode="Menu", cursor=0)
    for _ in range(11):
        step("down", mode="Menu")
    wmap = step("confirm", mode="WorldMap", shot="worldmap-region")
    assert wmap["mode"] == "WorldMap", wmap
    step("action", mode="Camp")
    step("cancel", mode="WorldMap")
    # Cycle regions & landmarks to verify WorldMap_RunFairyEntry (RW-44.002) if Fairy Village landmark is listed.
    found_fairy = False
    for _ in range(8):
        cur = step("next", mode="WorldMap")
        if cur.get("fairy_village") == "1":
            found_fairy = True
            break
        for _ in range(12):
            cur = step("right", mode="WorldMap")
            if cur.get("fairy_village") == "1":
                found_fairy = True
                break
        if found_fairy:
            break
    if found_fairy:
        step("confirm", mode="FairyVillage", shot="worldmap-fairy")
        step("cancel", mode="WorldMap")
    step("cancel", mode="Menu")
    step("cancel", mode="Field")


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
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            check_house_guard_and_mcneil(step)
        for old in run.glob("*.png"):
            old.unlink()
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            saved_state = traverse_field_and_save_camera(step)
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            reload_and_return_to_npc(step, *saved_state)
        captures = sorted(run.glob("*.png"))
        assert len(captures) >= 4, [p.name for p in captures]
        assert len({check_capture(path, terrain=path.name != "worldmap-fairy.png") for path in captures}) == len(
            captures
        )
        for path in captures:
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable.resolve(), args.output.resolve()))
