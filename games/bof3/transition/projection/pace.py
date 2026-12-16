"""Field step clock, including desert, wandering actors and battle handoffs."""

import re

from . import MODE, MOTION, Projection, bridge


def install(out: Projection) -> None:
    out.headers("include", "session_pace.h")

    def adapt(path: str, *changes: tuple[str, str]) -> None:
        text = out.files[path] if path in out.files else out.source(path)
        for old, new in changes:
            if text.count(old) != 1:
                raise ValueError(f"unexpected field pacing in {path}: {old}")
            text = text.replace(old, new)
        out.files[path] = '#include "session_pace.h"\n' + text

    adapt(
        "src/engine/actor/task/actor_run_interactions.c",
        ("(u16)g_EncounterSteps", "session_steps()"),
        (
            "g_ScenarioState.last_encounter_steps = result;",
            "session_phase_set(result);",
        ),
    )
    for mode in ("game_camera_look", "game_menus"):
        adapt(f"{MODE}/{mode}.c", ("g_EncounterSteps = 0;", "session_steps_set(0);"))

    area = "src/overlays/area"
    adapt(
        f"{area}/shared/Area_WalkStep.inc.c",
        ("= g_EncounterSteps;", "= session_steps();"),
        ("g_EncounterSteps = value2 + 1;", "session_steps_set(value2 + 1);"),
        ("g_EncounterSteps = value2 + 2;", "session_steps_set(value2 + 2);"),
    )
    adapt(
        f"{area}/shared/Area_SpawnWeightedActor.inc.c",
        (
            "g_EncounterSteps = g_EncounterStepThreshold - 5;",
            "session_steps_set(session_threshold() - 5u);",
        ),
    )
    adapt(
        f"{area}/area189/13/area189_13.c",
        ("g_EncounterSteps           = 0;", "session_steps_set(0);"),
        ("g_EncounterStepThreshold = value;", "session_threshold_set(value);"),
        ("g_EncounterSteps++;", "session_steps_set(session_steps() + 1);"),
        (
            "(u16)g_EncounterSteps >= g_EncounterStepThreshold",
            "session_steps() >= session_threshold()",
        ),
        ("g_EncounterSteps = 0;", "session_steps_set(0);"),
    )

    # The low half of the leader's battle action flags occupies the same bytes
    # as the field threshold. Only a wipe skips the normal post-battle reroll.
    adapt(
        f"{MODE}/game_update.c",
        (
            "case GAME_REQUEST_BATTLE:",
            "case GAME_REQUEST_BATTLE:\n            g_EncounterStepThreshold = session_pace_release();",
        ),
        (
            "g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;",
            "session_pace_resume(g_EncounterStepThreshold);\n    g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;",
        ),
    )
    # Sparring sorts complete actor rows, including the leader's threshold.
    adapt(
        "src/overlays/scenario/scena06/00/beyd_battles.c",
        (
            "member            = g_Game.members[i];",
            "if (!i) g_EncounterStepThreshold = session_pace_release();\n                        member = g_Game.members[i];",
        ),
        (
            "g_Game.members[j] = member;",
            "g_Game.members[j] = member;\n                        if (!i) session_pace_resume(g_EncounterStepThreshold);",
        ),
    )
    actors(out)


def actors(out: Projection) -> None:
    table = out.take_table(
        r"ActorStepCallback g_ActorPaceStepHandlers\[ACTOR_PACE_COUNT\]\s*=\s*([^;]+);",
        "actor pacing",
    )
    if re.findall(r"Actor_Pace(\w+)", table) != [
        "Free",
        "Free",
        "Free",
        "Free",
        "ByPartyStep",
        "ByPartyStepDouble",
        "ByPartyStepBit1",
    ]:
        raise ValueError("unexpected actor pacing order")
    path = f"{MOTION}/actor_wander.c"
    text, count = re.subn(
        r"g_ActorPaceStepHandlers\[([^\]]+)\]\(", r"actor_pace(\1, ", out.source(path)
    )
    if count != 12:
        raise ValueError("unexpected actor pacing uses")
    start = text.index("MATCH void Actor_UpdateWander(")
    out.files[path] = text[:start] + bridge("actor_pace.inc") + "\n" + text[start:]
