"""Shared replay paths, environment and controller vocabulary."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
REPLAYS = ROOT / "games/bof3/tests/replays"
ENVIRONMENT = {"video": "offscreen", "audio": "dummy", "gpu": "vulkan", "packs": []}
VANILLA = (
    "# bof3-replay-v1 vanilla=true fast_cd=false text=1 rollback=false desert=false "
    "no_encounters=false exp=1 zenny=1 drops=1 rng=original skip_logo=false"
)
BUTTONS = {
    "up": "up",
    "down": "down",
    "left": "left",
    "right": "right",
    "start": "menu",
    "select": "select",
    "cross": "confirm",
    "circle": "cancel",
    "square": "aux_west",
    "triangle": "aux_north",
    "l1": "previous",
    "r1": "next",
    "l2": "action",
    "r2": "leader",
    "l3": "l3",
    "r3": "r3",
}
