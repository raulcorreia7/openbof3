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


def forage(out: Projection) -> None:
    """Replace only the three-step walking interaction, preserving each image's height probe."""
    paths = out.git(
        "grep",
        "-l",
        "g_PlCharWalkInteractStepHandlers",
        out.revision,
        "--",
        "src/overlays/plchar/*.c",
    )
    dispatch = {}
    starts = {}
    table = (
        r"Callback g_PlCharWalkInteractStepHandlers\[PLCHAR_WALK_INTERACT_STEPS\]\s*=\s*\{\s*"
        r"(PlChar_StartFacingInteract|PlChar_WalkStep),\s*PlChar_RunFacingInteract,\s*PlChar_AdvanceScript\s*\};"
    )
    for entry in paths.splitlines():
        path = entry.split(":", 1)[1]
        folder = path.rsplit("/", 1)[0]
        text = out.source(path)
        if "SYS_DISPATCH_TASK(g_PlCharWalkInteractStepHandlers, step, g_Self);" in text:
            if folder in dispatch:
                raise ValueError(f"duplicate forage dispatch in {folder}")
            dispatch[folder] = (path, text)
            continue
        found = re.findall(table, text)
        if len(found) != 1 or folder in starts:
            raise ValueError(f"unexpected forage handlers in {path}")
        starts[folder] = found[0]
        out.files[path] = re.sub(table, "", text)
    if dispatch.keys() != starts.keys() or len(dispatch) != 18:
        raise ValueError("unexpected forage image set")
    overlay = bridge("forage_overlay.inc")
    for folder, (path, text) in dispatch.items():
        out.headers(folder, "session_forage.h")
        out.files[path] = replace_handler(
            text,
            "void PlChar_RunWalkInteractMode",
            f"#define PLCHAR_START_INTERACT() {starts[folder]}()\n" + overlay,
        )
    out.headers(PARTY, "session_forage.h")
    out.files[f"{PARTY}/party_leader.c"] += '\n#include "hooks/mods.h"\n' + bridge(
        "forage.inc"
    )

    # The native slot map exports this pickup at the same address as a route
    # handler in plp012. Keep the image-specific entry point, sharing its effects.
    probe = "src/overlays/plchar/plp678/00/plchar_probe_cell_spawn.c"
    text = out.source(probe)
    pickup = '#include "overlays/plchar/shared/PlChar_PickUpCell.inc.c"'
    if text.count(pickup) != 1:
        raise ValueError("unexpected plp678 pickup provider")
    out.files[probe] = text.replace(
        pickup,
        '#include "session_forage.h"\n'
        "MATCH s32 PlChar_PickUpCell(s16 x, s16 y) {\n"
        "    return party_forage_cell(x, y, CHAR_SPAWN_CUE_SCALE, PlChar_SpawnActor);\n}",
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
    out.files[f"{PARTY}/party_leader.c"] += "\n" + bridge("party_modes.inc")
