"""Route party angle ramps through each session's field resource."""

from . import MOTION, Projection, bridge, replace_handler

TASK = "src/engine/actor/task"
AREA = "src/overlays/area"
HEADER = '#include "session_actor_turn.h"\n'


def _change(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f"unexpected turn ramp reference: {old}")
    return text.replace(old, new)


def _publish(out: Projection, path: str, text: str) -> None:
    if "g_ActorTurnRamps" in text:
        raise ValueError(f"unbound turn ramp in {path}")
    out.files[path] = HEADER + text


def _slope(out: Projection) -> None:
    path = f"{MOTION}/actor_facing_pick.c"
    text = _change(
        out.current(path),
        "g_ActorTurnRamps[n].flags & 1",
        "session_actor_turn_locked(n)",
    )
    start = text.index("        g_ActorTurnRamps[n].frames_xy")
    end = text.index("    SELF(Actor)->angle.z = g_ActorFacingAngles", start)
    # Use the full counter for division before storing the signed byte timers.
    if text[start:end].count("g_ActorTurnRamps[n]") != 8:
        raise ValueError("unexpected slope turn")
    text = (
        text[:start]
        + """        work = SELF(Actor);
        angle = g_ActorFacingAngles[(u8)facing];
        if ((u8)(facing - 5) < 2 && g_ActorFacingAngles[3] < (work->angle.z & ANGLE_MASK)) {
            angle += ONE;
        }
        session_actor_turn_start(n, work->counter * 2, work->counter * 4,
            (angle_x - work->angle.x) / (work->counter * 2),
            (angle_y - work->angle.y) / (work->counter * 2),
            ((s16)angle - (work->angle.z & ANGLE_MASK)) / (work->counter * 4));
        return;
    }
    session_actor_turn_stop(n);
"""
        + text[end:]
    )
    _publish(out, path, text + "\n" + bridge("actor_turn.inc"))


def _walk(out: Projection) -> None:
    path = "src/engine/area/map/area_move_route.c"
    text = _change(
        out.current(path),
        "    s32    index;\n    s8     old_a;\n    s8     old_b;",
        "    struct SessionTurnDelta turn;",
    )
    pinned_anchor = "        index = (s8)slot;"
    live_anchor = "        index = Psx_TurnRampSlot((s8)slot, ACTOR_TURN_RAMP_COUNT);"
    if text.count(live_anchor) == 1:
        start = text.index(live_anchor)
    elif text.count(pinned_anchor) == 1:
        start = text.index(pinned_anchor)
    else:
        raise ValueError("unexpected walking turn index anchor")
    end = text.index("\n    }", start)
    if text[start:end].count("g_ActorTurnRamps[index]") != 7:
        raise ValueError("unexpected walking turn")
    text = (
        text[:start]
        + """        turn = session_actor_turn_step((s8)slot);
        SELF(Actor)->angle.x += turn.x;
        SELF(Actor)->angle.y += turn.y;
        SELF(Actor)->angle.z += turn.z;"""
        + text[end:]
    )
    _publish(out, path, text)


def _area(out: Projection) -> None:
    path = f"{AREA}/area048/13/area048_13.c"
    _publish(
        out,
        path,
        replace_handler(
            out.current(path),
            "void Area_LightCountReset",
            """MATCH void Area_LightCountReset(void) {
    g_AreaTowerLightCount = 0;
    session_actor_turn_lock(1);
}""",
        ),
    )
    path = f"{AREA}/area108/14/area108_14.c"
    text = _change(out.current(path), "    u8* active;\n", "")
    _publish(
        out,
        path,
        _change(
            text,
            "active = &g_ActorTurnRamps[1].flags;\n    *active |= 1;",
            "session_actor_turn_lock(1);",
        ),
    )
    path = f"{AREA}/area135/14/area135_14.c"
    _publish(
        out,
        path,
        _change(
            out.current(path),
            "g_ActorTurnRamps[3].flags |= 1;",
            "session_actor_turn_lock(3);",
        ),
    )
    path = f"{AREA}/area145/14/area145_14.c"
    _publish(
        out,
        path,
        replace_handler(
            out.current(path),
            "void Area_MirrorStartTurn",
            """MATCH void Area_MirrorStartTurn(void) {
    u8* index = &g_ScratchPad.cells.bytes[1];
    *index = g_CurrentActor - g_PartyActors;
    session_actor_turn_mirror(*index, 16, ANGLE_45);
    g_ScriptState->flags |= 8;
}""",
        ),
    )
    path = f"{AREA}/shared/Area_StepToGround.inc.c"
    text = out.current(path)
    start = text.index("    g_ActorTurnRamps[0].frames_xy")
    end = text.index(";", text.index("g_ActorTurnRamps[0].delta.x")) + 1
    _publish(
        out,
        path,
        text[:start] + "    session_actor_turn_pitch(0, work->timer, 64);" + text[end:],
    )


def install(out: Projection) -> None:
    out.headers("include", "session_actor_turn.h")
    for unit, signature in (
        ("ramp_clear", "void Actor_TurnRampClear"),
        ("ramp_step", "void Actor_TurnRampStep"),
        ("random", "u8 Actor_TurnRandom"),
    ):
        path = f"{TASK}/actor_turn_{unit}.c"
        text = replace_handler(out.current(path), signature)
        if "MATCH " in text or text.count('#include "engine/game/00/game_00.h"') != 1:
            raise ValueError(f"unexpected turn provider in {path}")
        out.files[path] = text
    _slope(out)
    _walk(out)
    _area(out)
    # The wait handler is already retired in favor of the schedule. Leave
    # no stale declaration for a future native consumer to bind by accident.
    wait = "src/engine/actor/ops/script_ops_wait.c"
    out.files[wait] = replace_handler(out.current(wait), "u8 Script_OpsRunWait")
    header = "include/sys/actor.h"
    out.files[header] = _change(
        out.current(header),
        "extern ActorTurnRamp g_ActorTurnRamps[ACTOR_TURN_RAMP_COUNT];",
        "",
    )
    out.drop_resident("g_ActorTurnRamps")
