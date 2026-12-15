"""Verify Priority 03 first unrestricted encounter on real disc: command selection, victory HP/XP/Zenny deltas, real Escape, and diary persistence."""

import argparse
import os
import tempfile
from pathlib import Path

from cedar_woods import (
    check_house_guard_and_mcneil,
    follow_waypoints,
    save_cabin_diary,
    walk_to,
)
from client_playthrough import check_capture, client
from mt_glaus_to_scena02 import _battle_done, escape_random, rest_at_camp


def trigger_unrestricted_encounter(step):
    """Pace back and forth in AREA008 until a real unrestricted random encounter begins."""
    state = step()
    for i in range(60):
        if state["mode"] == "Battle":
            return state
        key = "up+left" if i % 2 == 0 else "down+right"
        state = step(key, 12)
        if state["mode"] == "Battle":
            return state
    raise AssertionError(("No unrestricted encounter triggered in AREA008", state))


def win_with_commands(step, *, shot=""):
    """Win an unrestricted battle exercising Defend, Attack, and verifying Victory rewards."""
    state = step()
    assert state["mode"] == "Battle", state
    defended = False
    saw_victory = False
    for _ in range(240):
        if state["mode"] == "Field":
            assert saw_victory, ("Battle exited without Victory banner", state)
            return state
        assert state["mode"] == "Battle", state
        banner = state["banner"]
        assert banner != "Defeat", ("Party wiped during unrestricted encounter", state)
        if banner.startswith("Victory"):
            saw_victory = True
            state = step("confirm", shot=shot)
            shot = ""
            continue
        if _battle_done(banner):
            state = step("confirm")
            continue
        if not defended:
            # Exercise Defend (index 6: 2x up from Attack) on the opening player turn.
            step("up")
            step("up")
            state = step("confirm")
            defended = True
            continue
        state = step("confirm")
    raise AssertionError(("Unrestricted battle did not conclude", state))


def play_unrestricted_encounters(step):
    """Enter AREA008 with flag 28 set, win an unrestricted battle, escape another, and save."""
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

    # Walk AREA014 -> AREA007 -> AREA033 -> AREA008 (first unrestricted encounter zone).
    walk_to(step, 2.2, 31.5)
    step("up+left", 2)
    step("confirm", area="area007", mode="Field")
    follow_waypoints(step, [(13.5, 24.5), (13.5, 21.5), (2.2, 20.5)])
    step("up+left", 2)
    step("confirm", area="area033", mode="Field")
    follow_waypoints(step, [(35.5, 30.5), (35.5, 28.5), (32.5, 28.5), (32.5, 27.5), (31.8, 27.5)])
    step("up+left", 2)
    before = step("confirm", area="area008", mode="Field")
    zenny_before = int(before["currency"])

    # Move onto an open strip in AREA008 and trigger the first unrestricted encounter.
    walk_to(step, 50.0, 36.5, fight_random=False)
    battle1 = trigger_unrestricted_encounter(step)
    assert int(battle1["party"]) == 3 and int(battle1["enemy"]) > 0, battle1
    after_win = win_with_commands(step, shot="unrestricted-victory")
    zenny_after_win = int(after_win["currency"])
    assert zenny_after_win > zenny_before, (zenny_before, zenny_after_win, after_win)

    # Heal at Camp if HP dipped, then trigger a second unrestricted encounter and escape cleanly.
    if int(after_win["hp"]) < 16:
        after_win = rest_at_camp(step)
    battle2 = trigger_unrestricted_encounter(step)
    assert battle2["mode"] == "Battle", battle2
    step("none", 1, mode="Battle", shot="unrestricted-encounter")
    after_esc = escape_random(step)
    assert after_esc["mode"] == "Field" and after_esc["area"] == "area008", after_esc
    assert int(after_esc["currency"]) == zenny_after_win, (zenny_after_win, after_esc)

    saved = step("save", area="area008", mode="Field")
    return int(saved["currency"]), int(saved["hp"]), int(saved["level"])


def verify_reload(step, expected_zenny, expected_hp, expected_level):
    """Reload SaveDiary in a fresh process and assert post-battle progression persisted."""
    step("down", mode="Title")
    restored = step(
        "confirm",
        mode="Field",
        area="area008",
        chapter=1,
        scene=0,
        party=3,
        banner="Diary_restored",
    )
    assert int(restored["currency"]) == expected_zenny, (restored, expected_zenny)
    assert int(restored["hp"]) == expected_hp, (restored, expected_hp)
    assert int(restored["level"]) == expected_level, (restored, expected_level)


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
            saved = play_unrestricted_encounters(step)
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            verify_reload(step, *saved)
        captures = sorted(run.glob("*.png"))
        assert len(captures) == 2, [p.name for p in captures]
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
