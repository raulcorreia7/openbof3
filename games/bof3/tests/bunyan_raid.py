"""Play from the Farm diary through Yraall Road ambush and Bunyan's Cabin raid."""

import argparse
import os
import tempfile
from pathlib import Path

from cedar_woods import (
    check_house_guard_and_mcneil,
    drain_dialogue,
    finish_battle,
    follow_waypoints,
    save_cabin_diary,
    walk_to,
)
from client_playthrough import check_capture, client


def drain_until_woodchop(step, *, expect_substrings=()):
    """Advance dialogue until entering the WoodChop trial."""
    seen = []
    state = step()
    for _ in range(300):
        if state["mode"] == "WoodChop":
            break
        if state["mode"] == "Dialogue":
            banner = state["banner"]
            if banner and (not seen or seen[-1] != banner):
                seen.append(banner)
            state = step("confirm")
            continue
        state = step("none")
    else:
        raise AssertionError(("Did not enter WoodChop mode", state, seen))
    joined = " ".join(seen)
    for token in expect_substrings:
        assert token in joined, (token, seen)
    return state, seen


def play_woodchop(step, *, target_logs=18, shot=""):
    """Play Bunyan's 30-second firewood chopping trial until completion."""
    state = step()
    assert state["mode"] == "WoodChop", state
    shot_taken = False
    for _ in range(2400):
        if state["mode"] != "WoodChop":
            return state
        logs = int(state["wood_logs"])
        ready = state["wood_ready"] == "1"
        if ready and logs < target_logs:
            want_shot = shot if (shot and not shot_taken and logs >= 4) else ""
            if want_shot:
                shot_taken = True
            state = step("action", shot=want_shot)
        else:
            state = step("none", 4)
    raise AssertionError(("WoodChop trial did not finish", state))


def play_yraall_and_bunyan_raid(step):
    """Reload Farm diary, complete Yraall Road ambush and Bunyan's Cabin raid, and save."""
    step("down", mode="Title")
    step(
        "confirm",
        mode="Field",
        area="area014",
        chapter=1,
        scene=0,
        party=3,
        banner="Diary_restored",
    )

    # AREA014 (Farm) -> east exit -> AREA033 -> AREA019 (Yraall Road).
    follow_waypoints(
        step,
        [(74.5, 31.5), (74.5, 33.5), (76.5, 33.5), (76.5, 35.0)],
        fight_random=True,
    )
    step("down+right", 2)
    step("confirm", area="area033", mode="Field")
    walk_to(step, 56.0, 30.5, fight_random=True)
    step("down+right", 2)
    step("confirm", area="area019", mode="Field")

    # Yraall Road intro trigger (Scene 3, step 0 -> sets flag 2).
    hit_intro = walk_to(step, 26.5, 27.5, fight_random=True, stop_on_dialogue=True)
    assert hit_intro["mode"] == "Dialogue" and hit_intro["scene"] == "3", hit_intro
    drain_dialogue(
        step,
        expect_substrings=("Wyndia", "something_to_eat", "Behind_that_tree"),
        shot="yraall-intro",
    )

    # Yraall Road Bunyan ambush trigger (Scene 3, step 10 -> sets flag 3) at exact x=22.0, y in [12, 13.5].
    follow_waypoints(step, [(22.5, 27.0), (22.5, 12.5)], fight_random=True)
    hit_ambush = walk_to(step, 21.5, 12.5, fight_random=True, stop_on_dialogue=True)
    assert hit_ambush["mode"] == "Dialogue" and hit_ambush["scene"] == "3", hit_ambush
    drain_dialogue(
        step,
        expect_substrings=("wait_here", "Mug_me", "Bunyan", "his_house"),
        shot="yraall-ambush",
    )

    # Return AREA019 -> AREA033 -> AREA014 -> AREA007 -> AREA033 -> AREA008.
    follow_waypoints(
        step,
        [
            (22.5, 13.5),
            (22.5, 27.5),
            (2.2, 27.5),
        ],
        fight_random=True,
    )
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")

    walk_to(step, 52.0, 30.5, fight_random=True)
    step("up+left", 2)
    step("confirm", area="area014", mode="Field")

    follow_waypoints(step, [(74.5, 34.5), (74.5, 31.5), (2.2, 31.5)], fight_random=True)
    step("up+left", 2)
    step("confirm", area="area007", mode="Field")

    follow_waypoints(step, [(13.5, 24.5), (13.5, 21.5), (2.2, 20.5)], fight_random=True)
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")

    follow_waypoints(
        step,
        [(35.5, 30.5), (35.5, 28.5), (32.5, 28.5), (32.5, 27.5), (31.8, 27.5)],
        fight_random=True,
    )
    step("up+left", 2)
    step("confirm", area="area008", mode="Field")

    # Walk through Cedar Woods to Bunyan's Cabin front door at (51, 22).
    follow_waypoints(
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
            (26.5, 12.5),
            (26.5, 10.5),
            (51.5, 10.5),
            (51.5, 22.0),
        ],
        fight_random=True,
    )

    # Non-Rei leader (Ryu): pressing Confirm at Bunyan's door refuses entry (MSG_SCENA01_007).
    step("up+left", 2)
    locked = step("confirm", mode="Dialogue", scene=5)
    assert float(locked["x"]) < 60.0, locked
    after_locked, _ = drain_dialogue(
        step,
        expect_substrings=("locked", "Rei_might_be_able"),
        shot="bunyan-locked",
    )
    assert float(after_locked["x"]) < 60.0, after_locked
    held_before_plate = int(after_locked["held"])

    # Rotate leader twice (Ryu -> Teepo -> Rei), then pick Bunyan's lock (MSG_SCENA01_008).
    step("leader", mode="Field")
    rei_lead = step("leader", mode="Field")
    assert "Rei" in rei_lead["banner"], rei_lead
    step("up+left", 2)
    step("confirm", mode="Dialogue", scene=5)
    inside, _ = drain_dialogue(
        step,
        expect_substrings=("Rei_picked_the_lock", "Nobody's_home", "Shhhhhhhhh"),
    )
    assert inside["area"] == "area008" and float(inside["x"]) >= 80.0, inside
    assert int(inside["held"]) == held_before_plate + 1, (held_before_plate, inside)

    # Trying to leave Bunyan's cabin before opening chest 4 triggers Scene_ShowBunyanWarning (Scene 21) at x=84.5.
    warn = walk_to(step, 85.0, 29.0, stop_on_dialogue=True)
    assert warn["mode"] == "Dialogue" and warn["scene"] == "21" and "take_off_yet" in warn["banner"], warn
    after_warn, _ = drain_dialogue(step, expect_substrings=("take_off_yet",))
    assert float(after_warn["x"]) >= 80.0 and after_warn["scene"] == "0", after_warn

    # Walk down to the cellar, open Chest id=4 (Bunyan's food), and trigger Scene_RunBunyanRaid (Scene 6).
    follow_waypoints(step, [(84.2, 30.5), (74.5, 30.5), (74.5, 25.8)])
    step("down+right", 2)
    cellar = step("confirm", area="area008", mode="Field")
    assert float(cellar["z"]) >= 48.0, cellar
    walk_to(step, 80.0, 50.2)
    step("up+right", 2)
    step("confirm", mode="Dialogue", scene=6)
    after_food, _ = drain_dialogue(
        step,
        expect_substrings=("There's_food", "Bunyan's_come_home", "distract_him"),
    )
    assert int(after_food["held"]) == held_before_plate + 2, (held_before_plate, after_food)

    # Return upstairs and exit through the front door -> Bunyan catches them outside & removes Rei.
    walk_to(step, 74.2, 50.8)
    step("up+left", 2)
    upstairs = step("confirm", area="area008", mode="Field")
    assert float(upstairs["z"]) <= 35.0, upstairs
    follow_waypoints(step, [(74.5, 30.5), (84.2, 30.5), (84.4, 29.3)])
    step("down+right", 2)
    step("confirm")
    wood_start, _ = drain_until_woodchop(
        step,
        expect_substrings=("up_to_no_good", "Mt._Glaus", "hostages", "chop_firewood", "Begin"),
    )
    assert wood_start["area"] == "area008" and int(wood_start["party"]) == 2, wood_start

    # Complete the 30-second firewood chopping trial (>= 16 logs) -> sets flag 7.
    play_woodchop(step, target_logs=18, shot="wood-chop")
    done, _ = drain_dialogue(step, expect_substrings=("Stop!", "go_after_Rei"))
    assert done["area"] == "area008" and done["scene"] == "0" and int(done["party"]) == 2, done
    if done["mode"] == "Battle":
        done = finish_battle(step)
    saved = step("save", area="area008", party=2)
    return int(saved["held"])


def verify_post_bunyan_reload(step, expected_held):
    """Reload post-Bunyan diary in a fresh process and verify persisted party & flag 7."""
    step("down", mode="Title")
    restored = step(
        "confirm",
        mode="Field",
        area="area008",
        chapter=1,
        scene=0,
        party=2,
        held=expected_held,
        banner="Diary_restored",
    )
    # Step east from (48.5, 17.5) toward Bunyan at (50, 18), guarded by (flag 5 & flag 7) -> MSG_SCENA01_091.
    walk_to(step, 49.5, 17.8, fight_random=True)
    step("down+right", 2)
    step("confirm", mode="Dialogue")
    drain_dialogue(step, expect_substrings=("Cat_doesn't_know",), shot="post-bunyan-reload")
    assert int(restored["party"]) == 2, restored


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
            expected_held = play_yraall_and_bunyan_raid(step)
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            verify_post_bunyan_reload(step, expected_held)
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
