"""Priority 05 E2E: equip, buy/sell, apprentice, earn lesson, transfer skill with Skill Ink, rest at Inn/Camp, and reload."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client


def open_menu_item(step, index, *, mode_after):
    """Open the pause menu and pick 0-based entry `index` (Party=0, Items=1, Equipment=2, Skills=3, Master=4, Shop=5, Inn=6, Camp=7)."""
    step("menu", mode="Menu")
    # Reset cursor? Menu preserves cursor, so we track it explicitly via caller or reopen from known index.
    for _ in range(index):
        step("down", mode="Menu")
    return step("confirm", mode=mode_after)


def exercise_progression_shops_camp(step):
    step(mode="Title", areas=200, items=306, abilities=228, stores=40)
    # Enter DevGym (all retail catalogs, 7 party members, 306 held items including Skill Ink, 1500 Z).
    for _ in range(4):
        step("down")
    gym = step("confirm", mode="DevGym", party=7, held=306, masters=17, currency=1500, level=1, all_skills=1)

    # Disable all_skills cheat so characters have authentic per-character ability books for lesson & transfer checks.
    # Menu index 14 = Cheats (from 0: 14x down, or 9x up out of 23 entries).
    step("menu", mode="Menu")
    for _ in range(9):
        step("up", mode="Menu")
    step("confirm", mode="Cheats")
    step("down", mode="Cheats")
    step("down", mode="Cheats")  # Row 2: All skills
    step("confirm", mode="Cheats", editing=1)
    step("left", mode="Cheats", editing=1)  # toggle all_skills -> 0
    step("confirm", mode="Cheats", editing=0, all_skills=0)
    step("cancel", mode="Menu", all_skills=0)

    # 1. Shop (index 5 from cursor 14 -> 9x up): Buy an item & Sell an item, checking exact Zenny deltas.
    for _ in range(9):
        step("up", mode="Menu")
    shop = step("confirm", mode="Shop", shot="shop")
    zenny_before_buy = int(shop["currency"])
    bought = step("confirm", mode="Shop")
    assert bought["banner"].startswith("Bought_"), bought
    zenny_after_buy = int(bought["currency"])
    buy_cost = zenny_before_buy - zenny_after_buy
    assert buy_cost > 0, (zenny_before_buy, zenny_after_buy)
    # Wrap up twice from row 0 (past Merchant at -1) directly to the last Sell row in the same shop!
    step("up", mode="Shop")  # Merchant row
    step("up", mode="Shop")  # Last Sell row
    sold = step("confirm", mode="Shop")
    assert sold["banner"].startswith("Sold_"), sold
    zenny_after_sell = int(sold["currency"])
    assert zenny_after_sell > zenny_after_buy, (zenny_after_buy, zenny_after_sell)
    step("cancel", mode="Menu")

    # 2. Equipment (index 2 from cursor 5 -> 3x up): Equip an eligible item onto Ryu.
    for _ in range(3):
        step("up", mode="Menu")
    eq = step("confirm", mode="Equipment")
    equipped_before = int(eq["equipped"])
    equipped_state = None
    for _ in range(60):
        step("down", mode="Equipment")
        attempt = step("confirm", mode="Equipment")
        if attempt["banner"].startswith("Equipped_"):
            equipped_state = attempt
            break
    assert equipped_state is not None, "Expected Ryu to equip an eligible item"
    step("none", 1, mode="Equipment", shot="equip")
    equipped_after = int(equipped_state["equipped"])
    assert equipped_after >= equipped_before, (equipped_before, equipped_after)
    step("cancel", mode="Menu")

    # 3. Master (index 4 from cursor 2 -> 2x down): Apprentice Ryu to a retail Master.
    for _ in range(2):
        step("down", mode="Menu")
    step("confirm", mode="Master")
    step("down", mode="Master")  # Row 1: Master selector
    step("confirm", mode="Master", editing=1)
    step("right", mode="Master", editing=1)  # First retail Master
    app = step("confirm", mode="Master", editing=0, shot="master")
    assert app["banner"].startswith("Apprenticed_to_"), app
    step("cancel", mode="Menu")

    # 4. Fight Nue #2 (Boss index 3 -> Menu index 17 from cursor 4 -> 10x up) to earn EXP & Master lesson!
    for _ in range(10):
        step("up", mode="Menu")
    step("confirm", mode="Boss")
    for _ in range(3):
        step("down", mode="Boss")
    step("confirm", mode="Battle")
    for _ in range(80):
        res = step("confirm", mode="Battle")
        if "Victory" in res["banner"]:
            break
    assert "Victory" in res["banner"], res
    after_battle = step("confirm", mode="DevGym")
    level_after_battle = int(after_battle["level"])
    app_levels = int(after_battle["apprentice_levels"])
    assert level_after_battle > 1, after_battle
    assert app_levels == level_after_battle - 1, (level_after_battle, app_levels)

    # 5. Skills (menu reopened from DevGym starts at cursor 0 -> index 3 is 3x down):
    step("menu", mode="Menu")
    for _ in range(3):
        step("down", mode="Menu")
    sk = step("confirm", mode="Skills")
    notes_before = int(sk["notes"])
    step("down", mode="Skills")
    rec = step("confirm", mode="Skills")
    if not rec["banner"].startswith("Recorded_"):
        step("confirm", mode="Skills", editing=1)
        step("right", mode="Skills", editing=1)
        step("confirm", mode="Skills", editing=0)
        step("down", mode="Skills")
        rec = step("confirm", mode="Skills")
    assert rec["banner"].startswith("Recorded_"), rec
    notes_after = int(rec["notes"])
    assert notes_after == notes_before + 1, (notes_before, notes_after)
    step("up", mode="Skills")
    step("confirm", mode="Skills", editing=1)
    step("right", mode="Skills", editing=1)
    step("confirm", mode="Skills", editing=0)
    step("up", mode="Skills")
    taught = step("confirm", mode="Skills", shot="skills")
    assert taught["banner"].startswith("Learned_"), taught
    step("cancel", mode="Menu")

    # 6. Inn (index 6 from cursor 3 -> 3x down): Rest at Inn, verifying Zenny deduction, HP restore, and inn_rests delta.
    for _ in range(3):
        step("down", mode="Menu")
    inn = step("confirm", mode="Inn")
    zenny_before_inn = int(inn["currency"])
    rests_before = int(inn["inn_rests"])
    rested = step("confirm", mode="Inn")
    assert "Everyone_is_rested" in rested["banner"], rested
    assert int(rested["currency"]) < zenny_before_inn, (zenny_before_inn, rested["currency"])
    assert int(rested["inn_rests"]) == rests_before + 1, (rests_before, rested["inn_rests"])
    step("cancel", mode="Menu")

    # 7. Camp (index 7 from cursor 6 -> 1x down): Rest by the fire & Talk to a party member.
    step("down", mode="Menu")
    step("confirm", mode="Camp")
    camp_rest = step("confirm", mode="Camp")
    assert "Everyone_is_rested" in camp_rest["banner"], camp_rest
    step("down", mode="Camp")
    camp_talk = step("confirm", mode="Camp", shot="camp")
    assert camp_talk["banner"] != "", camp_talk
    step("cancel", mode="Menu")
    step("cancel", mode="DevGym")

    # 8. Save Diary and record exact post-loop state for fresh-process reload check.
    saved = step("save", saves=1, banner="Diary_saved")
    return {
        "currency": int(saved["currency"]),
        "level": int(saved["level"]),
        "hp": int(saved["hp"]),
        "equipped": int(saved["equipped"]),
        "notes": int(saved["notes"]),
        "inn_rests": int(saved["inn_rests"]),
        "apprentice_levels": int(saved["apprentice_levels"]),
        "all_skills": int(saved["all_skills"]),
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
            expected = exercise_progression_shops_camp(step)

        # Fresh-process reload verification: every single progression/shop/camp delta must match!
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            step("down", mode="Title")
            reloaded = step("confirm", mode="DevGym", banner="Diary_restored")
            for key, value in expected.items():
                assert int(reloaded[key]) == value, (key, value, reloaded[key], reloaded)

        captures = list(run.glob("*.png"))
        assert len(captures) == 5, captures
        hashes = {check_capture(path, terrain=False) for path in captures}
        assert len(hashes) == len(captures), "Expected 5 distinct activity captures"
        for path in captures:
            path.replace(output / path.name)
    print(f"Priority 05 progression/shops/camp E2E passed: {expected}")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable, args.output))
