"""Actor movement setup and per-tick movement decisions."""

from . import MOTION, Projection, bridge, replace_handler


def install(out: Projection) -> None:
    out.headers(MOTION, "session_movement_step.h")
    path = f"{MOTION}/actor_movement_step.c"
    text = out.current(path)
    header = '#include "engine/slus/slus.h"'
    if text.count(header) != 1:
        raise ValueError(f"unexpected actor movement include in {path}")
    if (
        "session_movement_step.h" in text
        or "movement_init_impl" in text
        or "movement_step_impl" in text
    ):
        raise ValueError(f"actor movement already projected in {path}")
    if text.count("MATCH ") != 2:
        raise ValueError(f"unexpected actor movement handlers in {path}")
    for signature in ("s8 Actor_MovementInit", "s8 Actor_MovementStep"):
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected actor movement handler {signature} in {path}")

    init_body = (
        "MATCH s8 Actor_MovementInit(void* entry, s8 dir_x, s8 dir_y, s16 vz_start, s16 vz_delta, "
        "u8 landing_script, u8 flags) {\n"
        "    return movement_init_impl(entry, dir_x, dir_y, vz_start, vz_delta, landing_script, flags);\n"
        "}"
    )
    step_body = (
        "MATCH s8 Actor_MovementStep(void* entry, s8 dir_x, s8 dir_y, s16 vz_start, s16 vz_delta, "
        "u8 landing_script, u8 flags) {\n"
        "    return movement_step_impl(entry, dir_x, dir_y, vz_start, vz_delta, landing_script, flags);\n"
        "}"
    )
    text = replace_handler(text, "s8 Actor_MovementInit", init_body)
    text = replace_handler(text, "s8 Actor_MovementStep", step_body)
    helpers = bridge("movement_step.inc")
    anchor = "MATCH "
    if text.count(anchor) != 2:
        raise ValueError(f"unexpected actor movement boundary in {path}")
    out.files[path] = text.replace(anchor, helpers + "\n" + anchor, 1)
