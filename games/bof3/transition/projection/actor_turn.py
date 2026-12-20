"""Field actor turn ramps and random facing decisions."""

from . import Projection, bridge, replace_handler

TASK = "src/engine/actor/task"


def install(out: Projection) -> None:
    out.headers("include", "session_actor_turn.h")

    header = '#include "engine/game/00/game_00.h"'
    helpers = bridge("actor_turn.inc")
    patches = (
        (
            f"{TASK}/actor_turn_ramp_clear.c",
            "void Actor_TurnRampClear",
            "MATCH void Actor_TurnRampClear(s32 index) {\n    actor_turn_ramp_clear_impl(index);\n}",
        ),
        (
            f"{TASK}/actor_turn_ramp_step.c",
            "void Actor_TurnRampStep",
            "MATCH void Actor_TurnRampStep(void* unused) {\n    actor_turn_ramp_step_impl();\n}",
        ),
        (
            f"{TASK}/actor_turn_random.c",
            "u8 Actor_TurnRandom",
            "MATCH u8 Actor_TurnRandom(Actor* record) {\n    return actor_turn_random_impl(record);\n}",
        ),
    )
    for path, signature, body in patches:
        text = out.files.get(path, out.source(path))
        if text.count(header) != 1:
            raise ValueError(f"unexpected actor turn include in {path}")
        if text.count("MATCH ") != 1:
            raise ValueError(f"unexpected actor turn handlers in {path}")
        if "session_actor_turn.h" in text:
            raise ValueError(f"actor turn already projected in {path}")
        text = replace_handler(text, signature, body)
        anchor = "MATCH "
        if text.count(anchor) != 1:
            raise ValueError(f"unexpected actor turn boundary in {path}")
        out.files[path] = text.replace(anchor, helpers + "\n" + anchor, 1)
