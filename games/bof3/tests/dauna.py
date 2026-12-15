"""Play from the mine opening to the Cedar Woods cabin using only client inputs."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client


def advance(step, **target):
    """Advance dialogue and allow scripted warps to finish."""
    state = step()
    for _ in range(180):
        if all(state[key] == str(value) for key, value in target.items()):
            return state
        assert state["mode"] in ("Dialogue", "Field"), state
        state = step("confirm" if state["mode"] == "Dialogue" else "none")
    raise AssertionError((target, state))


def breath(step, scene, enemy, shot):
    advance(step, mode="Battle", scene=scene, enemy=enemy)
    step("down", mode="Battle", enemy_art=2, shot=shot)
    step("confirm", mode="Battle")
    won = step("confirm", mode="Battle")
    assert "Victory" in won["banner"], won
    step("confirm")


def escape(step):
    step(mode="Title", areas=200)
    step("confirm", area="area004", party=1, hp=15)
    breath(step, 5, 29, "gary-mogu")

    # The camera is diagonal. Walk south around the trench, east to the
    # ramp, north up it, then east to the passage into the next mine room.
    step("down+left", 145, mode="Field")
    step("down+right", 180, mode="Field")
    step("up+right", 270, mode="Field")
    portal = step("down+right", 150, area="area024", mode="Field", shot="mine-passage")
    assert float(portal["x"]) > 117, portal
    step("confirm", area="area024")
    advance(step, mode="Choice", scene=8)
    step(shot="dragon-question", banner="Yes")
    step("confirm")
    advance(step, mode="Field", scene=0)

    # The room entrance is the passable threshold at (4, 24). Clear its
    # north wall before turning toward the miners.
    step("down+right", 26)
    step("up+right", 43)
    miner = step("down+right", 280, mode="Dialogue", scene=6)
    # The attempted step into column 20 triggers the fight without moving.
    assert 19.9 < float(miner["x"]) < 20, miner
    breath(step, 6, 25, "miner-engineer")
    step("up+right", 34)
    step("down+right", 812, mode="Field")
    step("down+left", 155, mode="Field")
    step("confirm", area="area002", shot="excavation")
    step("down+left", 85)
    worker = step("down+right", 100, mode="Dialogue", scene=7)
    assert 43 <= float(worker["x"]) < 44, worker
    breath(step, 7, 12, "worker-operator")


def train(step):
    advance(step, area="area025", scene=11)
    step("none", 145, mode="Cage", cage_presses=0)
    # Each pair of 60 Hz host frames delivers one press to the 30 Hz scene.
    step("right", 2, mode="Cage", cage_presses=0)
    for count in range(1, 31):
        step("right", 2, mode="Cage", cage_presses=count)
    step(mode="Cage", shot="train-cage")
    step("right", 2, chapter=1, area="area009", hp=20)
    woods = step("none", 36, mode="Dialogue", scene=1, shot="cedar-woods")
    assert "Cedar_Woods" in woods["banner"], woods
    advance(step, area="area010", mode="Dialogue", scene=2)
    advance(step, area="area010", mode="Field", scene=0, chapter=1)
    step(shot="cabin", hp=20, party=1, appearance=9)
    step("save", saves=1)
    step("menu", mode="Menu")
    for _ in range(14):
        step("down")
    step("confirm", mode="Cheats")
    step("up")
    step("confirm", editing=1)
    step("right", party=1, all_skills=0)
    step("cancel", editing=0, party=1)
    for _ in range(2):
        step("confirm", editing=1)
        step("right", editing=1)
        step("confirm", editing=0, party=7, all_skills=1, held=306, genes=18)
    step("up")  # Keep fishing lures
    for keep, held in ((True, 306), (False, 305)):
        step("confirm", editing=1)
        step("right" if keep else "left", editing=1)
        step("confirm", editing=0)
        step("cancel", mode="Menu")
        for _ in range(6):
            step("up")
        step("confirm", mode="Fishing")
        # Let cast power peak, then keep the line under tension until it breaks.
        step("none", 30)
        step("confirm")
        for _ in range(5):
            step("confirm", 16)
        snapped = step("confirm", 7, held=held)
        assert "snapped" in snapped["banner"], snapped
        step("cancel", mode="Menu")
        if keep:
            for _ in range(6):
                step("down")
            step("confirm", mode="Cheats")
    step("cancel", mode="Field")
    step("load", area="area010", party=1, all_skills=0, appearance=9, held=0)


def main(executable, output):
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to exercise the client on a supplied disc.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        with client(executable, run, run / "profile", "--size", "640x360", "--dev") as step:
            escape(step)
            train(step)
        captures = list(run.glob("*.png"))
        assert len(captures) == 9
        assert len({check_capture(path, terrain=True) for path in captures}) == len(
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
