"""Play the supplied USA disc with an explicitly provided PCSX ReARMed software core."""

import os
import sys
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client


def main(executable: Path, output: Path) -> int:
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    core = os.getenv("OPENBOF_TEST_CORE")
    if not core or not os.getenv("BOF3_DISC"):
        return 77
    options = ("--core", core, "--size", "640x480")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"
        with client(executable, run, profile, *options) as step:
            step("none", 1200, "prologue", mode="Compat")
            step("none", 550)
            step("menu", 12)
            step("none", 188, "title")
            step("menu", 18)
            step("none", 480, "new-game")
            step("confirm", 18)
            step("none", 135)
            step("menu", 25)
            step("none", 250, "config")
            step("confirm", 18)
            step("none", 750, "dauna")
            step("save", saves=1)
            step("none", 80, "dialogue")
            step("confirm", 15)
            state = step("none", 270, "mine", card=131072, xruns=0)
            assert int(state["pcm"]) > 2_000_000 and int(state["audible"]) > 0, state
            step("load", loads=1)
            step("none", 79, "restored")
        assert next((profile / "compat").glob("*.srm")).stat().st_size == 131072
        assert next((profile / "compat").glob("*.state")).stat().st_size > 0
        with client(executable, run, profile, *options) as step:
            step("none", 170)
            step("load", loads=1)
            step("none", 79, "reopened")
        frames = {p.stem: check_capture(p) for p in run.glob("*.png")}
        assert frames["dialogue"] == frames["restored"] == frames["reopened"], frames
        assert len(set(frames.values())) == 7, frames
        for path in run.glob("*.png"):
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    sys.exit(main(*map(Path, sys.argv[1:])))
