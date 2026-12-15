"""Priority 04 E2E: boss phase transitions, spell cast, Trygon dragon transformation, and Revert restoration."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client


def find_ryu_turn(step):
    """Advance non-Ryu party turns by defending until Ryu (actor_id=0) is active."""
    state = step(mode="Battle")
    for _ in range(12):
        if int(state.get("actor_id", -1)) == 0:
            return state
        # Action::Defend is index 6 (2x up from Attack=0)
        step("up", mode="Battle")
        step("up", mode="Battle")
        state = step("confirm", mode="Battle")
        assert state["banner"] != "Defeat", ("Party wiped waiting for Ryu", state)
    raise AssertionError(f"Never reached Ryu's turn: {state}")


def open_dev_boss(step):
    """Launch from Title into the disc Boss selector with full retail tables, 18 genes, and all skills."""
    step(mode="Title", areas=200, items=306, abilities=228)
    for _ in range(4):
        step("down")
    step(
        "confirm",
        mode="DevGym",
        all_skills=1,
        party=7,
        genes=18,
        masters=17,
        held=306,
    )
    step("menu", mode="Menu")
    for _ in range(6):
        step("up")
    step("confirm", mode="Boss")
    for _ in range(3):
        step("down", mode="Boss")
    start = step("confirm", mode="Battle", shot="boss-start")
    assert int(start["bosses"]) >= 35, start
    assert int(start["boss_overlays"]) >= 35, start
    assert int(start["enemy_art"]) > 0, start
    assert int(start["party_art"]) > 0, start
    assert int(start["transformed"]) == 0, start
    return start


def exercise_boss_spell_dragon_and_revert(step):
    start = open_dev_boss(step)
    enemy_hp_initial = int(start["enemy_hp"])
    assert enemy_hp_initial > 0, start

    # 1. Cast a spell on the first living party member's turn (Rei has all_skills=1 and high AP).
    step("down", mode="Battle")  # Ability
    step("confirm", mode="Battle", banner="Select_an_ability")
    # Pick an early offensive spell (index 3 in sorted learned_ids).
    for _ in range(3):
        step("down", mode="Battle")
    after_spell = step("confirm", mode="Battle", shot="boss-spell")
    assert "used_" in after_spell["banner"] or "_HP" in after_spell["banner"], after_spell
    assert int(after_spell["spell_fx"]) >= 1, after_spell

    # Verify mid-battle Item picker and Equip submenu open and cancel cleanly.
    step("action", mode="Battle")
    step("cancel", mode="Battle")
    step("menu", mode="Battle")
    step("cancel", mode="Battle")

    # 2. Wait for Ryu's turn, verify the retail 3-gene cap, and transform into Dragon form.
    ryu = find_ryu_turn(step)
    human_hp_before_dragon = int(ryu["hp"])
    ap_before_dragon = int(ryu["ap"])
    assert ap_before_dragon >= 8, ryu
    for _ in range(4):
        step("down", mode="Battle")  # Action::Dragon
    step("confirm", mode="Battle", banner="Choose_genes,_then_Fuse")
    # Select gene 0 (Flame), gene 1 (Frost), gene 2 (Thunder), then verify 4th gene is capped.
    step("confirm", mode="Battle")
    step("down", mode="Battle")
    step("confirm", mode="Battle")
    step("down", mode="Battle")
    step("confirm", mode="Battle")
    step("down", mode="Battle")
    capped = step("confirm", mode="Battle")
    assert capped["banner"] == "Select_up_to_3_genes", capped
    # Deselect Thunder (2) and Frost (1) so Flame (5 AP) leaves enough AP to survive upkeep and Revert cleanly.
    step("up", mode="Battle")  # index 2 (Thunder)
    step("confirm", mode="Battle")  # deselect Thunder
    step("up", mode="Battle")  # index 1 (Frost)
    step("confirm", mode="Battle")  # deselect Frost
    step("up", mode="Battle")  # index 0 (Flame)
    step("up", mode="Battle")  # wrap to Fuse (index 18)
    transformed = step("confirm", mode="Battle", shot="boss-dragon")
    assert "transformed_into_flame_whelp" in transformed["banner"], transformed
    assert int(transformed["transformed"]) == 1, transformed
    assert int(transformed["party_art"]) > 0, transformed
    assert int(transformed["hp"]) > human_hp_before_dragon, (
        "Dragon HP should exceed human HP",
        transformed,
        human_hp_before_dragon,
    )
    assert int(transformed["ap"]) <= ap_before_dragon - 5, (
        "Flame Whelp fusion must deduct 5 AP",
        transformed,
        ap_before_dragon,
    )

    # 3. Wait for Ryu's turn in Dragon form, then cast Revert (last entry in known_skills -> 1x up from 0).
    ryu_dragon = find_ryu_turn(step)
    assert int(ryu_dragon["transformed"]) == 1, ryu_dragon
    ap_before_revert = int(ryu_dragon["ap"])
    step("down", mode="Battle")  # Action::Ability
    step("confirm", mode="Battle", banner="Select_an_ability")
    step("up", mode="Battle")  # Wrap to Revert (id=217, appended last by splice_form)
    reverted = step("confirm", mode="Battle", shot="boss-reverted")
    assert "used_Restore_Form" in reverted["banner"], reverted
    assert int(reverted["transformed"]) == 0, reverted
    assert int(reverted["party_art"]) > 0, reverted
    assert int(reverted["hp"]) <= human_hp_before_dragon, (
        "Human HP template should be restored on Revert",
        reverted,
        human_hp_before_dragon,
    )
    assert int(reverted["ap"]) <= ap_before_revert, reverted

    # 4. Defeat the boss (also checking boss Escape block & phase reactions).
    ryu_post = find_ryu_turn(step)
    assert int(ryu_post["transformed"]) == 0, ryu_post
    step("cancel", mode="Battle")
    esc = step("confirm", mode="Battle")
    assert esc["banner"] == "Cannot_escape!", ("Boss encounter must block Escape", esc)
    final = esc
    for _ in range(60):
        if "Victory" in final["banner"]:
            break
        final = step("confirm", mode="Battle")
    assert "Victory" in final["banner"], final
    assert int(final["reactions"]) >= 1, ("Expected at least one boss phase reaction", final)
    step("none", 1, mode="Battle", shot="boss-victory")
    step("confirm", mode="DevGym")
    step("save", saves=1, banner="Diary_saved")
    return {
        "boss_start_hp": enemy_hp_initial,
        "dragon_hp": int(transformed["hp"]),
        "reverted_hp": int(reverted["hp"]),
        "reactions": int(final["reactions"]),
    }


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
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            summary = exercise_boss_spell_dragon_and_revert(step)

        # Fresh-process reload verification
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            step("down", mode="Title")
            step("confirm", mode="DevGym", banner="Diary_restored", genes=18)

        captures = list(run.glob("*.png"))
        assert len(captures) == 5, captures
        hashes = {check_capture(path, terrain=False) for path in captures}
        assert len(hashes) == len(captures), "Expected 4 distinct battle captures"
        for path in captures:
            path.replace(output / path.name)
    print(f"Priority 04 boss/spell/dragon/revert E2E passed: {summary}")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable, args.output))
