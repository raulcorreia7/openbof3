"""Pushed rock collision probes, hit responses and projectile hit tests."""

from . import Projection, bridge, remove_handlers

ROCK = "src/engine/actor/task/actor_rock.c"


def install(out: Projection) -> None:
    text = out.current(ROCK)
    if "session_rock_collision.h" in text:
        raise ValueError(f"rock collision already projected in {ROCK}")
    handlers = (
        "static bool Actor_RockHit",
        "static s32 Actor_RockIsBlockedAhead",
        "s32 Actor_RockIsBlockedAtEdge",
        "static s32 Actor_RockIsPointBlocked",
        "s32 Actor_RockIsCellBlocked",
        "static u8 Actor_ProjectileTestHit",
    )
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected rock handler in {ROCK}: {signature}")
    if '#include "engine/game/00/game_00.h"' not in text:
        raise ValueError(f"unexpected rock provider in {ROCK}")
    text = remove_handlers(text, *handlers)
    for signature in handlers:
        if f"MATCH {signature}(" in text:
            raise ValueError(f"rock handler remained in {ROCK}: {signature}")
    header = "src/engine/actor/task/task.h"
    declarations = out.current(header)
    old = "Actor_RockIsCellBlocked();"
    if declarations.count(old) != 1 or text.count("Actor_RockIsCellBlocked(") != 1:
        raise ValueError("unexpected rock settling probe")
    out.files[header] = declarations.replace(
        old, "Actor_RockIsCellBlocked(s32 raw_x, s32 raw_y);"
    )
    out.files[ROCK] = text + "\n" + bridge("rock_collision.inc")
    out.headers("src/engine/actor/task", "session_rock_collision.h")
