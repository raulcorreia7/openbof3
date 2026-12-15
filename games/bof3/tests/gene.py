"""Verify leader checks and persistent Mutant, Reverse and Trance discoveries."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client
from dauna import breath


def approach(step):
    step(mode="Title", areas=200)
    step("confirm", area="area004", party=1)
    breath(step, 5, 29, "opening")
    visit(step, 123, 24)
    step(genes=4, found_genes=0)

    # Reach actor 633 at (16, 17) on foot from the eastern entrance.
    step("up+left", 428, mode="Field")
    step("up+right", 22, mode="Field")
    reached = step("up+left", 50, mode="Field", shot="chrysm")
    assert 16 <= float(reached["x"]) < 17 and 17 <= float(reached["z"]) < 18, reached
    return {"x": reached["x"], "z": reached["z"]}


def collect(step, position):
    step("leader", banner="Leader____/____Nina", **position)
    step("confirm", mode="Dialogue", genes=4, found_genes=0)
    nina = step("none", 90, mode="Dialogue", shot="nina")
    assert nina["banner"].startswith("I_feel_something"), nina
    step("confirm", mode="Field", genes=4, found_genes=0, **position)

    step("leader", banner="Leader____/____Rei", **position)
    step("leader", banner="Leader____/____Ryu", **position)
    step("confirm", mode="Dialogue", genes=4, found_genes=0)
    ryu = step("none", 90, mode="Dialogue", shot="ryu")
    assert "Ryu_hears_the_voice_of_The_Brood" in ryu["banner"], ryu
    step("confirm", mode="Dialogue", genes=5, found_genes=1)
    found = step("none", 60, mode="Dialogue", shot="trance", active_media=309)
    assert found["banner"] == "You_found_the_Trance_gene!", found
    step("confirm", genes=5, found_genes=1)
    # The discovery sound keeps the field locked after the text closes.
    locked = step("down+right", 60, mode="Field", **position)
    assert int(locked["audible"]) > int(ryu["audible"]), locked
    step("none", 290, mode="Field", genes=5, found_genes=1, **position)
    step("confirm", mode="Field", genes=5, found_genes=1, **position)
    step("save", saves=1, banner="Diary_saved")


def visit(step, destination, origin):
    step("menu", mode="Menu")
    for _ in range(12):
        step("up")
    step("confirm", mode="WorldMap", destination=origin)
    for _ in range(destination - origin):
        step("down")
    step("confirm", mode="Field", area=f"area{destination:03}", party=3)


def crystal(step, name, before):
    step("confirm", mode="Dialogue", genes=4 + before, found_genes=before)
    voice = step("none", 80, mode="Dialogue")
    assert "Ryu_hears_the_voice_of_The_Brood" in voice["banner"], voice
    after = {"genes": 5 + before, "found_genes": before + 1}
    step("confirm", mode="Dialogue", **after)
    step(
        "none",
        80,
        mode="Dialogue",
        banner=f"You_found_the_{name}_gene!",
        shot=name.lower(),
        **after,
    )
    step("confirm", **after)
    step("none", 240, mode="Field", **after)
    step("confirm", mode="Field", **after)


def discoveries(step):
    step(mode="Title", areas=200)
    step("confirm", area="area004", party=1)
    breath(step, 5, 29, "opening")

    # The northern path turns west twice on the approach to (22, 6).
    visit(step, 75, 24)
    step("down+right", 26)
    step("up+right", 600)
    step("up+left", 69)
    step("up+right", 257)
    step("up+left", 17)
    step("up+right", 17)
    step("up+left", 17)
    crystal(step, "Mutant", 0)

    # Follow the bends in the southern trail to the crystal at (29, 45).
    visit(step, 93, 75)
    for east, south in (
        (43, 26),
        (17, 103),
        (17, 51),
        (17, 51),
        (17, 86),
        (18, 17),
        (17, 52),
        (17, 137),
    ):
        step("down+right", east, mode="Field")
        step("down+left", south, mode="Field")
    crystal(step, "Reverse", 1)

    visit(step, 123, 93)
    step("up+right", 26)
    step("up+left", 471)
    crystal(step, "Trance", 2)
    step("save", saves=1, banner="Diary_saved")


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
        with client(executable, run, profile, "--size", "640x360") as step:
            position = approach(step)
            collect(step, position)

        # A fresh process cannot reuse the original party or pickup state.
        with client(executable, run, profile, "--size", "640x360") as step:
            step("down", mode="Title")
            restored = {
                "mode": "Field",
                "area": "area123",
                "party": 3,
                "genes": 5,
                "found_genes": 1,
            }
            step("confirm", banner="Diary_restored", **restored, **position)
            step("confirm", **restored, **position)
            step("none", 160, shot="restored", **restored, **position)

        chain = run / "discoveries"
        with client(executable, run, chain, "--size", "640x360") as step:
            discoveries(step)
        with client(executable, run, chain, "--size", "640x360") as step:
            step("down", mode="Title")
            step(
                "confirm",
                mode="Field",
                area="area123",
                genes=7,
                found_genes=3,
                banner="Diary_restored",
            )
            step("confirm", mode="Field", genes=7, found_genes=3)

        captures = list(run.glob("*.png"))
        assert len(captures) == 8
        hashes = {check_capture(path, terrain=True) for path in captures}
        assert len(hashes) == len(captures)
        for path in captures:
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable.resolve(), args.output.resolve()))
