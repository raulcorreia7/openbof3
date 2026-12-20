"""Group actor motion bindings with the movement providers of the same image."""

from . import MOTION, Projection, bridge, replace_handler


def install(out: Projection) -> None:
    out.headers(MOTION, "session_actor_motion.h")
    adapters = bridge("actor_motion.inc")
    for unit, name, owner, flag in (
        ("apply_velocity", "ApplyVelocity", "movement_step", "APPLY"),
        ("reset_motion", "ResetMotion", "cell_staging", "RESET"),
    ):
        path = f"{MOTION}/actor_{unit}.c"
        text = replace_handler(out.current(path), f"void Actor_{name}")
        if "MATCH " in text or "session_actor_motion.h" in text:
            raise ValueError(f"unhandled actor motion provider in {path}")
        out.files[path] = text
        target = f"{MOTION}/actor_{owner}.c"
        guard = f"ACTOR_MOTION_BRIDGE_{flag}"
        out.files[target] = (
            out.current(target) + f"\n#define {guard}\n{adapters}\n#undef {guard}\n"
        )
