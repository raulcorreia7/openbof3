"""Actor motion integration and reset."""

from . import MOTION, Projection, bridge, replace_handler


def _attach(
    out: Projection, path: str, signature: str, flag: str, inc_text: str
) -> None:
    text = out.files[path] if path in out.files else out.source(path)
    if "session_actor_motion.h" in text or flag in text:
        raise ValueError(f"actor motion already projected in {path}")
    if text.count("MATCH ") != 1 or text.count(f"MATCH {signature}(") != 1:
        raise ValueError(f"unexpected actor motion handlers in {path}")
    attached = f"#define {flag}\n{inc_text}\n#undef {flag}"
    out.files[path] = replace_handler(text, signature, attached)


def install(out: Projection) -> None:
    out.headers(MOTION, "session_actor_motion.h")
    inc_text = bridge("actor_motion.inc")
    _attach(
        out,
        f"{MOTION}/actor_apply_velocity.c",
        "void Actor_ApplyVelocity",
        "ACTOR_MOTION_BRIDGE_APPLY",
        inc_text,
    )
    _attach(
        out,
        f"{MOTION}/actor_reset_motion.c",
        "void Actor_ResetMotion",
        "ACTOR_MOTION_BRIDGE_RESET",
        inc_text,
    )
