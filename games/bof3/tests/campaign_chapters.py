"""Table-driven real-disc E2E playthrough for campaign chapters SCENA02+."""

import argparse
import os
import tempfile
from pathlib import Path

from client_playthrough import check_capture, client

# (overlay, sequence_index, shot_name, expect_battle_or_dialogue)
CHAPTER_SPECS = [
    (2, 0, "scena02-manor", True),
    (3, 0, "scena03-wyndia", True),
    (4, 0, "scena04-tower", True),
    (5, 0, "scena05-contest", True),
    (6, 0, "scena06-rhapala", True),
    (7, 0, "scena07-angel", True),
    (8, 0, "scena08-adult", True),
    (9, 0, "scena09-factory", True),
    (10, 0, "scena10-sea", True),
    (11, 0, "scena11-voyage", True),
    (12, 0, "scena12-ship", True),
    (13, 0, "scena13-dragnier", True),
    (14, 0, "scena14-desert", True),
    (15, 0, "scena15-myria", True),
    (16, 0, "scena16-title-intro", False),
]


def _battle_done(banner):
    return (
        banner in ("Escaped", "Defeat")
        or banner.startswith("Victory")
        or banner.endswith("_fled")
    )


def _drain_chapter_scene(step, shot="", allow_cancel=False):
    """Advance dialogue, choices, warps, and scripted battles until Field scene 0."""
    state = step()
    shot_taken = False
    seen_dialogue = 0
    seen_battle = False
    for _ in range(420):
        mode = state["mode"]
        if mode == "Battle":
            seen_battle = True
            banner = state["banner"]
            want = shot if (shot and not shot_taken) else ""
            if want:
                shot_taken = True
            if _battle_done(banner):
                state = step("confirm", shot=want)
            else:
                state = step("confirm", shot=want)
            continue
        if mode == "Dialogue":
            seen_dialogue += 1
            want = shot if (shot and not shot_taken) else ""
            if want:
                shot_taken = True
            state = step("confirm", shot=want)
            continue
        if mode == "Choice":
            state = step("confirm")
            continue
        if mode == "Field" and (state["scene"] == "0" or allow_cancel):
            if shot and not shot_taken:
                state = step("none", shot=shot)
                shot_taken = True
            if state["scene"] != "0" and allow_cancel:
                state = step("cancel")
            return state, seen_dialogue, seen_battle
        state = step("none")
    raise AssertionError(("Chapter scene did not return to Field", state))


def _open_chapters(step):
    step("menu", mode="Menu")
    step("up")
    return step("confirm", mode="Chapters", chapters=20)


def run_chapter_specs(executable, output):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"
        saved_targets = []
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            for _ in range(4):
                step("down")
            step("confirm", mode="DevGym", area="dev_gym")
            current_overlay = 0
            for overlay, sequence, shot, interactive in CHAPTER_SPECS:
                page = _open_chapters(step)
                while current_overlay < overlay:
                    page = step("down", mode="Chapters")
                    current_overlay += 1
                while current_overlay > overlay:
                    page = step("up", mode="Chapters")
                    current_overlay -= 1
                for _ in range(sequence):
                    page = step("right", mode="Chapters")
                state = step("confirm", chapter=overlay)
                assert state["mode"] in ("Field", "Dialogue", "Choice", "Battle"), state
                landed, _, _ = _drain_chapter_scene(step, shot=shot, allow_cancel=not interactive)
                assert landed["mode"] == "Field", landed
                if interactive:
                    assert landed["scene"] == "0", landed
                assert int(landed["chapter"]) in (overlay, overlay + 1), landed
                saved_targets.append((int(landed["chapter"]), landed["area"]))
                step("save", area=landed["area"])

            # Verify SCENA17 (Epilogue/Credits/Clear Save) through SCENA19 are loaded in the 20-chapter browser.
            _open_chapters(step)
            step("down", mode="Chapters", overlay=17, transitions=32, messages=1)
            step("down", mode="Chapters", overlay=18)
            step("down", mode="Chapters", overlay=19)
            step("cancel")

        # Fresh-process reload of the final saved chapter diary.
        final_chapter, final_area = saved_targets[-1]
        with client(executable, run, profile, "--size", "640x360", "--dev") as step:
            step("down", mode="Title")
            reloaded = step(
                "confirm",
                mode="Field",
                area=final_area,
                chapter=final_chapter,
                banner="Diary_restored",
                shot="campaign-reload",
            )
            assert reloaded["area"] == final_area, reloaded

        captures = sorted(run.glob("*.png"))
        assert len(captures) == len(CHAPTER_SPECS) + 1, [p.name for p in captures]
        digests = {check_capture(path, terrain=True) for path in captures}
        assert len(digests) >= len(CHAPTER_SPECS), (len(digests), [p.name for p in captures])
        for path in captures:
            path.replace(output / path.name)
    return 0


def main(executable, output):
    if not __debug__:
        raise RuntimeError("The playthrough requires Python assertions")
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to exercise campaign chapters on a supplied disc.")
        return 77
    return run_chapter_specs(executable, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    raise SystemExit(main(args.executable.resolve(), args.output.resolve()))
