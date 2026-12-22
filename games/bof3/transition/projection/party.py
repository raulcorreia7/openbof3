"""Field actors, route terrain and movement dispatch."""

import re

from . import (
    MODE,
    MOTION,
    PARTY,
    Projection,
    bridge,
    remove_handlers,
    replace_handler,
)


def field(out: Projection) -> None:
    # The same projection handles the leader and the camera's independent pad read.
    out.headers(PARTY, "session_field.h")
    for path, signature in (
        (f"{PARTY}/party_order.c", "void Party_ReadFieldInput"),
        (f"{MODE}/game_requests.c", "bool Game_GetInput"),
    ):
        out.files[path] = replace_handler(out.source(path), signature)
    # Keep the EXE addition separate from the GAME overlay's actor providers.
    order = f"{PARTY}/party_order.c"
    out.files[order] = (
        replace_handler(out.files[order], "u8 Party_CountOrder")
        + '\n#include "hooks/mods.h"\n'
        + bridge("roster.inc")
    )
    battlers = f"{PARTY}/party_battlers_clear.c"
    out.files[battlers] = out.source(battlers) + "\n" + bridge("roster_add.inc")
    out.headers(PARTY, "roster.h")
    leader = f"{PARTY}/party_leader.c"
    text = out.source(leader)
    start = text.index("MATCH static void Party_UpdateWalkSpeed(void) {")
    if text[start:].count("MATCH ") != 2:
        raise ValueError("unexpected leader walk dispatch")
    follower = f"{PARTY}/party_follower.c"
    for path, body in (
        (leader, text[:start]),
        (follower, out.source(follower)),
    ):
        # Both walk handlers have already decremented the timer on this first step.
        if body.count("Actor_MovementUpdate();") != 1:
            raise ValueError(f"unexpected walk start in {path}")
        out.files[path] = '#include "session_field.h"\n' + body.replace(
            "Actor_MovementUpdate();", "field_begin_walk();"
        )
    out.files[leader] += bridge("field.inc")
    idle = "src/engine/area/map/area_idle_actor.c"
    out.files[idle] = replace_handler(out.source(idle), "void Area_StepIdleActorTimer")


def steps(out: Projection) -> None:
    staging = f"{MOTION}/actor_cell_staging.c"
    out.headers(MOTION, "walk_cells.h", "session_walk.h")
    out.files[staging] = (
        out.source(staging) + "\n" + bridge("walk.inc", "walk_steering.inc")
    )
    for path, signatures in (
        (
            f"{MOTION}/actor_snap_facing.c",
            ("void Actor_SnapFacing", "bool Actor_SnapFacingByCells"),
        ),
        (
            "src/engine/area/map/area_walk_turn.c",
            (
                "void Area_WalkTurnFromHighStep",
                "void Area_CheckWalkCells",
                "void Area_FillWideWalkCells",
            ),
        ),
        ("src/engine/area/map/area_is_step_too_high.c", ("s32 Area_IsStepTooHigh",)),
    ):
        text = remove_handlers(out.source(path), *signatures)
        if "MATCH " in text:
            raise ValueError(f"unhandled walk provider in {path}")
        out.files[path] = text
    for role in ("Leader", "Follower"):
        path = f"{PARTY}/party_{role.lower()}.c"
        out.files[path] = replace_handler(out.files[path], f"void Party_{role}Walk")
    out.files[f"{PARTY}/party_leader.c"] += "\n" + bridge("party_walk.inc")
    out.headers(PARTY, "session_party_walk.h")


def arrival(out: Projection) -> None:
    """Keep the timer in field.inc and both arrival handlers beside the walk providers."""
    idle = "src/engine/area/map/area_idle_actor.c"
    remaining = replace_handler(out.files[idle], "void Area_UpdateIdleActor")
    if "MATCH " in remaining:
        raise ValueError("unexpected remaining idle actor handler")
    out.files[idle] = remaining
    staging = f"{MOTION}/actor_cell_staging.c"
    out.files[staging] = replace_handler(
        out.files[staging],
        "void Actor_EndFieldStep",
        '#include "engine/party/party/session_field.h"\n' + bridge("walk_arrival.inc"),
    )
    out.headers(MOTION, "session_arrival.h")


def velocity(out: Projection) -> None:
    area = "src/engine/area/map"
    walk = f"{area}/area_walk.c"
    corners = f"{area}/area_cell_corners.c"
    text = out.source(walk)
    for name in ("Area_RunWalk", "Area_SetWalkVelocity", "Area_ScrollUpdateWalk"):
        text = replace_handler(text, f"void {name}")
    out.files[walk] = text + "\n" + bridge("walk_velocity.inc")
    out.files[corners] = replace_handler(
        out.source(corners), "void Area_CheckWalkStepHeight"
    )
    out.headers(area, "session_walk.h")


def actors(out: Projection) -> None:
    """Preserve the pinned dispatch order without writable function tables."""
    leader = f"{PARTY}/party_leader.c"
    follower = f"{PARTY}/party_follower.c"
    for path, role in ((leader, "Leader"), (follower, "Follower")):
        for name in (f"Update{role}", f"{role}Start", f"{role}Run"):
            out.files[path] = replace_handler(out.files[path], f"void Party_{name}")
    out.files[leader] = replace_handler(out.files[leader], "void Party_LeaderIdle")
    dispatch = []
    for group in ("Mode", "Step"):
        dispatch.append(
            f"static void field_{group.lower()}_dispatch(int follower, unsigned index) {{"
        )
        for role in ("Follower", "Leader"):
            name = f"g_Party{role}{group}Handlers"
            pattern = rf"Callback {name}\[\w+\]\s*=\s*\{{([^}}]+)\}};"
            table = out.take_table(pattern, f"field handlers for {name}")
            if role == "Follower":
                dispatch.append("if (follower) {")
            dispatch.append("switch (index) {")
            for slot, token in enumerate(table.strip().rstrip(",").split(",")):
                handler = token.strip()
                if handler == "0":
                    continue
                if not handler.isidentifier():
                    raise ValueError(f"invalid {name} handler {handler}")
                dispatch.append(f"case {slot}: {handler}(); return;")
            dispatch.append("default: return; }")
            if role == "Follower":
                dispatch.append("}")
        dispatch.append("}")
    out.headers(PARTY, "session_actor.h")
    out.files[leader] += "\n" + "\n".join(dispatch) + "\n" + bridge("field_actor.inc")


def script_walk(out: Projection) -> None:
    """Keep the original attachment, message and fade effects beside the route interpreter."""
    effects = out.source(f"{PARTY}/party_script_walk.c")
    effects = effects[effects.index("MATCH void Party_ScriptWalkWaitMessage") :]
    effects = replace_handler(effects, "void Party_FadeInUpdate")
    dispatch = []
    for group, target in (
        ("Move", "move"),
        ("ScriptWalk", "phase"),
        ("FadeIn", "entry"),
    ):
        name = f"g_Party{group}StepHandlers"
        pattern = rf"Callback {name}\[\w+\]\s*=\s*(\{{[^;]+\}});"
        table = out.take_table(pattern, f"script handlers for {name}")
        dispatch.append(f"static const Callback script_{target}[] = {table};")
    out.headers(PARTY, "session_script_walk.h")
    out.files[f"{PARTY}/party_leader.c"] += "\n".join(
        ["", *dispatch, bridge("script_walk.inc"), effects]
    )


def roster(out: Projection) -> None:
    """The marker offsets are read only by the opening roll, beside the party order providers."""
    pattern = r"Cell2 s_BattleStartOffsets\[BATTLE_START_OFFSET_COUNT\]\s*=\s*([^;]+);"
    offsets = out.take_table(pattern, "battle start offset table")
    declaration = (
        f"static const Cell2 roster_offsets[BATTLE_START_OFFSET_COUNT] = {offsets};\n"
    )
    out.files[f"{PARTY}/party_order.c"] += (
        "\n" + declaration + bridge("roster_swap.inc")
    )


def walk_cells(out: Projection) -> None:
    """Project the original scratch layout onto the per-world terrain policy."""
    walk = f"{PARTY}/party_field_walk.c"
    text = remove_handlers(
        out.source(walk),
        "void Party_FloorDamageRun",
        "void Party_FloorDamageStart",
        "void Party_FloorDamageBlink",
        "s32 Party_GetWalkType",
        "static s32 Party_GetWalkTypeSingle",
        "static s32 Party_GetWalkTypeWide",
        "static u8 Party_EvalWalkCells3",
        "static s32 Party_EvalWalkCells5",
        "s32 Party_ClassifyStepCell",
        "static bool Party_ResolveBlockedFacing",
        "static s32 Party_MapSpecialCellAction",
        "static bool Party_IsLedgeFacingMatch",
        "static s32 Party_IsStepTooHighRead",
        "static s32 Party_CellsSplitLayerMismatch",
    )
    if "MATCH " in text:
        raise ValueError("unhandled party walk provider")
    # Keep one overlay unit for the movement and damage projections.
    out.files[walk] = text[: text.index("#define PARTY_WALK_CELL_3_COUNT")]
    layout = "\n".join(
        line
        for line in text.splitlines()
        if line.startswith(("#define PARTY_WALK_CELL_", "#define PAD_"))
    )
    out.files[f"{PARTY}/party_walk_start.c"] += (
        "\n"
        + layout
        + "\n"
        + bridge(
            "walk_cells.inc", "walk_dispatch.inc", "walk_sample.inc", "walk_damage.inc"
        )
    )
    out.headers(PARTY, "walk_cells.h", "walk_dispatch.h")

    table = (
        r"Callback g_PartyFloorDamageStepHandlers\[PARTY_FLOOR_DAMAGE_STEP_COUNT\]\s*=\s*"
        r"\{\s*Party_FloorDamageStart,\s*Party_FloorDamageBlink\s*\};"
    )
    out.take_table(table, "floor damage dispatch")


def jump(out: Projection) -> None:
    path = f"{PARTY}/party_jump.c"
    phases = ["Start", "Launch", "Travel", "Fall", "Land"]
    text = out.source(path)
    for step in ["Update", *phases]:
        text = replace_handler(text, f"void Party_Jump{step}")
    if "MATCH " in text:
        raise ValueError("unhandled jump provider")
    out.files[path] = text
    table = r"Callback g_PartyJumpStepHandlers\[PARTY_JUMP_STEP_COUNT\][^;]+;"
    rows = out.take_table(table, "jump dispatch")
    if re.findall(r"Party_Jump(\w+)", rows) != phases:
        raise ValueError("unexpected jump dispatch")
    out.files[f"{PARTY}/party_walk_start.c"] += "\n" + bridge("jump.inc")
    out.headers(PARTY, "session_jump.h")


def ladder(out: Projection) -> None:
    path = f"{PARTY}/party_ladder.c"
    text = replace_handler(out.source(path), "void Party_LadderTransitUpdate")
    phases = set()
    for group, order in (
        ("Transits", "UpRun DownUpdate"),
        (
            "UpStepHandlers",
            "UpGrab UpLeave UpEnter WaitFadeIn UpClimb UpDismount UpExitBegin UpExit",
        ),
        (
            "DownStepHandlers",
            "DownApproachBegin DownApproach DownTurn DownTurnWait DownLower DownLeave DownEnter WaitFadeIn DownDescend DownDismount",
        ),
    ):
        pattern = rf"Callback g_PartyLadder{group}\[\w+\][^;]+;"
        rows = out.take_table(pattern, f"ladder {group}")
        if re.findall(r"Party_Ladder(\w+)", rows) != order.split():
            raise ValueError(f"unexpected ladder dispatch in {group}")
        phases.update(order.split())
    for name in sorted(phases):
        text = replace_handler(text, f"void Party_Ladder{name}")
    if "MATCH " in text:
        raise ValueError("unhandled ladder provider")
    out.files[path] = text
    out.files[f"{PARTY}/party_walk_start.c"] += "\n" + bridge("ladder.inc")
    out.headers(PARTY, "session_ladder.h")


def transit(out: Projection) -> None:
    """Keep the original dispatch order when transferring cell and area transitions."""
    for group, order in (
        ("CellWalk", "CellWalkStart CellWalkMove"),
        ("FallThrough", "FallThroughStart FallThroughSpin"),
        (
            "WalkTransit",
            "WalkExitBegin WalkExit WalkEnterBegin WalkEnterFadeWait WalkEnter",
        ),
    ):
        pattern = rf"Callback g_Party{group}StepHandlers\[\w+\]\s*=\s*([^;]+);"
        table = out.take_table(pattern, f"{group} dispatch")
        if re.findall(r"Party_(\w+)", table) != order.split():
            raise ValueError(f"unexpected {group} dispatch")
    out.headers(PARTY, "session_cell_walk.h", "session_arrival.h")
    out.files[f"{PARTY}/party_leader.c"] += "\n" + bridge(
        "cell_walk.inc", "transit.inc"
    )


def modes(out: Projection) -> None:
    """Retire party frame dispatch and leader/follower switch, menu, gather and personal modes."""
    frame = f"{PARTY}/party_run_frame.c"
    text = replace_handler(out.source(frame), "void Party_RunFrame")
    if "MATCH " in text:
        raise ValueError("unhandled party frame provider")
    out.files[frame] = text

    switch_path = f"{MODE}/game_leader_switch.c"
    text = remove_handlers(
        out.source(switch_path),
        "void Game_LeaderSwitchUpdate",
        "static s32 Game_LeaderSwitchTestSpot",
        "static s32 Game_LeaderSwitchTestPath",
        "void Game_LeaderSwitchGather",
        "void Game_LeaderSwitchSpinDarken",
        "void Game_LeaderSwitchPlaceMembers",
        "void Game_LeaderSwitchSpinRestore",
        "void Game_LeaderSwitchEnd",
        "void Game_MenuRun",
        "void Game_MenuRequest",
        "void Game_MenuWaitClose",
        "void Game_BattleGatherUpdate",
        "void Game_BattleGatherStart",
        "void Game_BattleGatherWait",
        "void Game_PersonalActionUpdate",
    )
    if "MATCH " in text:
        raise ValueError("unhandled leader switch or mode provider")
    out.files[switch_path] = text

    follower_modes = "src/engine/area/map/area_idle_actor_update.c"
    out.files[follower_modes] = remove_handlers(
        out.source(follower_modes),
        "void Area_WaitLeaderSwitch",
        "void Area_WaitMenu",
        "void Area_FollowerDoNothing",
        "void Area_FollowerPersonalAction",
    )

    for group, order in (
        (
            "LeaderSwitch",
            "LeaderSwitchGather LeaderSwitchSpinDarken LeaderSwitchPlaceMembers LeaderSwitchSpinRestore LeaderSwitchEnd",
        ),
        ("MenuRun", "MenuRequest MenuWaitClose"),
        ("BattleGather", "BattleGatherStart BattleGatherWait"),
    ):
        pattern = rf"Callback g_Game{group}StepHandlers\[\w+\]\s*=\s*([^;]+);"
        table = out.take_table(pattern, f"{group} dispatch")
        if re.findall(r"Game_(\w+)", table) != order.split():
            raise ValueError(f"unexpected {group} dispatch")

    offsets_pattern = (
        r"s8 s_EntityPlacementOffsets\[ENTITY_PLACEMENT_OFFSET_COUNT\]\s*=\s*([^;]+);"
    )
    offsets_raw = out.take_table(offsets_pattern, "leader switch placement offsets")
    expected_offsets = [
        0x00,
        0x03,
        0x03,
        0x00,
        0xFE,
        0x02,
        0x01,
        0x04,
        0xFD,
        0x00,
        0x00,
        0x03,
        0xFE,
        0xFE,
        0xFC,
        0x01,
        0x00,
        0xFD,
        0xFD,
        0x00,
        0x02,
        0xFE,
        0xFF,
        0xFC,
        0x03,
        0x00,
        0x00,
        0xFD,
        0x02,
        0x02,
        0x04,
        0xFF,
    ]
    parsed_offsets = [
        int(token, 0) for token in re.findall(r"0x[0-9A-Fa-f]+|-?\d+", offsets_raw)
    ]
    if parsed_offsets != expected_offsets:
        raise ValueError("unexpected leader switch placement offsets")

    out.headers(PARTY, "session_party_modes.h")
    leader_path = f"{PARTY}/party_leader.c"
    if (
        "Psx_PartyActorSlot" in out.files[leader_path]
        and '#include "platform/seams.h"' not in out.files[leader_path]
    ):
        out.files[leader_path] = (
            '#include "platform/seams.h"\n' + out.files[leader_path]
        )
    out.files[leader_path] += "\n" + bridge("party_modes.inc")


def collision(out: Projection) -> None:
    """Retire area reach/clearance/cell-blocking and in-area ladder climb handlers + dispatch tables."""
    coll = "src/engine/area/collision"
    for group, order in (
        (
            "ClimbStepHandlers",
            "Area_GrabLadder Area_ClimbMount Area_ClimbLadder Area_ClimbDismount",
        ),
        (
            "ClimbMountStepHandlers",
            "Area_ClimbMountApproachBeginStep Area_ClimbMountApproachStep Area_ClimbMountTurnStep Area_ClimbMountTurnWaitStep Area_ClimbMountLowerStep",
        ),
        (
            "ClimbDismountStepHandlers",
            "Area_ClimbDismountBeginStep Area_ClimbDismountRiseStep Area_ClimbDismountExitBeginStep Area_ClimbDismountExitStep",
        ),
        (
            "ClimbFollowerStepHandlers",
            "Area_GrabLadder Area_ClimbMount Area_ClimbFollowerLadder Area_ClimbDismount",
        ),
    ):
        pattern = rf"Callback g_Area{group}\[\w+\]\s*=\s*\{{[^}}]+\}};"
        table = out.take_table(pattern, f"area {group}")
        if re.findall(r"Area_\w+", table) != order.split():
            raise ValueError(f"unexpected {group}")

    for path, sigs in (
        (f"{MOTION}/actor_in_range.c", ("u8 Actor_IsInRange", "s8 Actor_FindInRange")),
        (f"{MODE}/game_party_size.c", ("s8 Game_FindPartyMemberAt",)),
        (
            "src/engine/area/map/area_actor_facing_step_x.c",
            ("s32 Area_GetActorFacingStepX",),
        ),
        (f"{coll}/area_is_within_reach.c", ("bool Area_IsWithinReach",)),
        (f"{coll}/area_reach_check.c", ("s32 Area_CheckReach",)),
        (
            f"{coll}/area_cell_blocked.c",
            (
                "u8 Area_CellIsBlocked",
                "s32 Area_IsStepTooHighAt",
                "s32 Area_CheckStepTooHigh",
            ),
        ),
        ("src/engine/area/map/area_grab_ladder.c", ("void Area_GrabLadder",)),
        (
            f"{coll}/area_height_sample.c",
            (
                "s16 Area_HeightSample",
                "s32 Area_HeightGet",
                "void Area_HeightEnableOffset",
                "s16 Area_HeightRead",
                "s32 Area_HeightReadStep",
            ),
        ),
        (f"{coll}/area_climb.c", ("void Area_Climb",)),
        (
            f"{coll}/area_climb_start.c",
            (
                "void Area_ClimbStartGrab",
                "void Area_ClimbMountApproachBegin",
                "s32 Area_ClimbMountApproach",
                "bool Area_ClimbMountTurn",
                "bool Area_ClimbMountTurnWait",
                "s32 Area_ClimbMountLower",
                "void Area_ClimbDismountBegin",
                "s32 Area_ClimbDismountRise",
                "bool Area_ClimbDismountExitBegin",
                "s32 Area_ClimbDismountExit",
                "void Area_ClimbUp",
                "void Area_ClimbDown",
                "void Area_ClimbJumpOff",
            ),
        ),
    ):
        text = remove_handlers(out.source(path), *sigs)
        if "MATCH " in text:
            raise ValueError(f"unhandled collision provider in {path}")
        out.files[path] = text

    out.files[f"{coll}/area_climb_ladder.c"] = remove_handlers(
        out.source(f"{coll}/area_climb_ladder.c"),
        "void Area_ClimbMount",
        "void Area_ClimbMountApproachBeginStep",
        "void Area_ClimbMountApproachStep",
        "void Area_ClimbMountTurnStep",
        "void Area_ClimbMountTurnWaitStep",
        "void Area_ClimbMountLowerStep",
        "void Area_ClimbLadder",
        "void Area_ClimbDismount",
        "void Area_ClimbDismountBeginStep",
        "void Area_ClimbDismountRiseStep",
        "void Area_ClimbDismountExitBeginStep",
        "void Area_ClimbDismountExitStep",
    )
    out.files[f"{coll}/area_climb_follower.c"] = remove_handlers(
        out.source(f"{coll}/area_climb_follower.c"),
        "void Area_ClimbFollower",
        "void Area_ClimbFollowerLadder",
    )
    order = f"{PARTY}/party_order.c"
    out.files[order] = replace_handler(out.files[order], "s16 Party_ClampFloorHeight")
    out.headers(coll, "session_collision.h")
    out.files[f"{coll}/area_climb_ladder.c"] += "\n" + bridge("area_collision.inc")
    heights = f"{coll}/area_height_set.c"
    out.files[heights] = out.source(heights) + "\n" + bridge("area_height.inc")


def actor_schedule(out: Projection) -> None:
    """Route actor scripts through the world schedule and native effect bindings."""
    folder = "src/engine/actor/script"
    out.headers(folder, "session_schedule.h")
    run = f"{folder}/script_run.c"
    out.files[run] = replace_handler(
        out.source(run), "u8 Script_Run", bridge("schedule.inc")
    )
