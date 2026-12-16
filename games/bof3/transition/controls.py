"""Route menu and scenario decisions to per-world systems in the private build snapshots."""

import re
import subprocess
import sys
from pathlib import Path


def source(repo: str, revision: str, path: str) -> str:
    return subprocess.check_output(
        ["git", "--no-replace-objects", "-C", repo, "show", f"{revision}:{path}"],
        text=True,
    )


def publish(path: Path, text: str) -> None:
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


def title_frontend(text: str) -> str:
    """Keep the original yielding loader and both draw passes in the frontend."""
    table = re.compile(
        r"/\*[^/]*\*/\s*static Callback s_TitleStepHandlers\[8\] = \{[^}]+\};"
    )
    bridge = Path(__file__).with_name("title.inc").read_text()
    text, count = table.subn(lambda _: bridge, text)
    if count != 1:
        raise ValueError("unexpected title handler table")
    # The loader may yield. Publish the new state only when that call returns.
    substitutions = {
        "    SYS_ClearCurrentThread();": "    SYS_ClearCurrentThread();\n    session_title_reset();",
        """        Title_UpdateStartButton();
        s_TitleStepHandlers[g_SysThreads[1].tail.title_screen.state]();""": "        session_title_dispatch();",
        "    u16 state;\n": "",
        "    state                   = g_UITitleState;\n": "",
        "    g_UITitleState          = state + 1u;\n": "",
    }
    for old, new in substitutions.items():
        if text.count(old) != 1:
            raise ValueError(f"unexpected title frontend around {old.strip()}")
        text = text.replace(old, new)
    return text


def replace_handler(text: str, signature: str, body: str = "") -> str:
    """Replace one pinned MATCH definition. Top-level braces start in column one."""
    anchor = f"MATCH {signature}("
    if text.count(anchor) != 1:
        raise ValueError(f"expected a single definition of {signature}")
    start = text.index(anchor)
    end = text.index("\n}", start) + 2
    if text[start:end].count("MATCH ") != 1:
        raise ValueError(f"unexpected boundary for {signature}")
    return text[:start] + body.rstrip() + text[end:]


def diary_source(text: str, here: Path) -> str:
    for name in (
        "ChooseSlot",
        "ConfirmCreate",
        "ConfirmOverwrite",
        "CreateSlot",
        "OverwriteSlot",
        "CheckCards",
        "ChoosePort",
        "ReportResult",
    ):
        text = replace_handler(text, f"void Menu_Save{name}")
    return (
        text
        + "\n"
        + (here / "diary.inc").read_text()
        + "\n"
        + (here / "diary_write.inc").read_text()
        + "\n"
        + (here / "diary_status.inc").read_text()
    )


def chapter_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    """Commit a deferred chapter change after the map is ready and before its setup stream."""
    mode = "src/engine/state/mode"
    path = f"{mode}/game_area_change.c"
    text = source(decomp, revision, path)
    marker = "    if (((s8)g_ScenarioState.flags_01 & SCENARIO_STATE_CHAPTER_ADVANCE)"
    counter = "    u8        counter;\n"
    if text.count(marker) != 1 or text.count(counter) != 1:
        raise ValueError("unexpected area entry")
    start = text.index(marker)
    end = text.index("\n    }", start) + len("\n    }")
    if "HOOK_CHAPTER_CHANGE" not in text[start:end]:
        raise ValueError("missing chapter observer")
    text = (text[:start] + "    advance_chapter_on_entry();" + text[end:]).replace(
        counter, ""
    )
    entry = text.index("MATCH void Game_EnterArea(")
    return {
        path: text[:entry] + (here / "chapter.inc").read_text() + "\n" + text[entry:],
        f"{mode}/session_chapter.h": (here / "session_chapter.h").read_text(),
    }


def cedar_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    scenario = "src/overlays/scenario/scena01/00"
    frame = f"{scenario}/scene_frame.c"
    text = source(decomp, revision, frame)
    # Preserve the order of entry checks and the interleaved providers.
    marker = "    u32* scene_flags;\n"
    if text.count(marker) != 1:
        raise ValueError("unexpected farm flag storage")
    text = text.replace(marker, "")
    start = text.index("    if (g_GameAreaId == AREA_ID_MCNEIL_BEFORE_NUE) {")
    end = text.index(
        "    if (g_GameAreaId == AREA_ID_CEDAR_WOODS_BUNYAN_BEFORE_NUE) {", start
    )
    text = text[:start] + "    cedar_enter_mcneil();\n" + text[end:]
    start = text.index("    if (g_GameAreaId == AREA_ID_FARM_BEFORE_NUE) {")
    end = text.index(
        "    if (g_GameAreaId == AREA_ID_MCNEIL_MANOR_AREA_BEFORE_NUE) {", start
    )
    text = text[:start] + "    cedar_enter_farm();\n" + text[end:]
    start = text.index("    if (g_GameAreaId == AREA_ID_CEDAR_WOODS_BEFORE_NUE) {")
    end = text.index("    if (g_GameAreaId == AREA_ID_FARM) {", start)
    text = text[:start] + "    cedar_enter_woods();\n" + text[end:]
    start = text.index("    if (g_GameAreaId == AREA_ID_YRAAL_WORLD_MAP_BEFORE_NUE ||")
    end = text.index("    g_ScenarioState.mode = 2;", start)
    text = text[:start] + "    cedar_enter_map();\n" + text[end:]
    anchor = "MATCH static void Scene_EnterCedarRegion("
    if text.count(anchor) != 1:
        raise ValueError("unexpected Cedar Woods entry")
    text = replace_handler(text, "void Scene_RunWoodsArrival")
    text = replace_handler(text, "void Scene_RunWakingCabin")
    text = replace_handler(
        text, "void Scene_RunYraallAmbush", (here / "ambush.inc").read_text()
    )
    text = text.replace(anchor, (here / "cedar.inc").read_text() + "\n" + anchor)
    return {
        frame: text,
        f"{scenario}/session_cedar.h": (here / "session_cedar.h").read_text(),
    }


def field_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    # The same projection handles the leader and the camera's independent pad read.
    party = "src/engine/party/party"
    result = {f"{party}/session_field.h": (here / "session_field.h").read_text()}
    for path, signature in (
        (f"{party}/party_order.c", "void Party_ReadFieldInput"),
        ("src/engine/state/mode/game_requests.c", "bool Game_GetInput"),
    ):
        result[path] = replace_handler(source(decomp, revision, path), signature)
    # Keep the EXE addition separate from the GAME overlay's actor providers.
    order = f"{party}/party_order.c"
    result[order] = (
        replace_handler(result[order], "u8 Party_CountOrder")
        + '\n#include "hooks/mods.h"\n'
        + (here / "roster.inc").read_text()
    )
    battlers = f"{party}/party_battlers_clear.c"
    result[battlers] = (
        source(decomp, revision, battlers)
        + "\n"
        + (here / "roster_add.inc").read_text()
    )
    result[f"{party}/roster.h"] = (here / "roster.h").read_text()
    leader = f"{party}/party_leader.c"
    text = source(decomp, revision, leader)
    start = text.index("MATCH static void Party_UpdateWalkSpeed(void) {")
    if text[start:].count("MATCH ") != 2:
        raise ValueError("unexpected leader walk dispatch")
    follower = f"{party}/party_follower.c"
    for path, body in (
        (leader, text[:start]),
        (follower, source(decomp, revision, follower)),
    ):
        # Both walk handlers have already decremented the timer on this first step.
        if body.count("Actor_MovementUpdate();") != 1:
            raise ValueError(f"unexpected walk start in {path}")
        result[path] = '#include "session_field.h"\n' + body.replace(
            "Actor_MovementUpdate();", "field_begin_walk();"
        )
    result[leader] += (here / "field.inc").read_text()
    idle = "src/engine/area/map/area_idle_actor.c"
    result[idle] = replace_handler(
        source(decomp, revision, idle), "void Area_StepIdleActorTimer"
    )
    mode = "src/engine/state/mode"
    requests = f"{mode}/game_action_requests.c"
    result[f"{mode}/session_world.h"] = (here / "session_world.h").read_text()
    result[requests] = (
        replace_handler(source(decomp, revision, requests), "bool Game_TryWorldMapExit")
        + '\n#include "hooks/mods.h"\n'
        + (here / "world_map.inc").read_text()
    )
    maps = "src/engine/worldmap"
    path = f"{maps}/worldmap.c"
    text = source(decomp, revision, path)
    for signature in (
        "u8 WorldMap_FindRegion",
        "WorldMapPoint* WorldMap_GetPoints",
        "void WorldMap_StepWalk",
        "void WorldMap_StepEntry",
        "void WorldMap_StepFlock",
        "void WorldMap_StepScript",
        "void WorldMap_DrawClouds",
    ):
        text = replace_handler(text, signature)
    result[f"{maps}/session_world.h"] = result[f"{mode}/session_world.h"]
    result[path] = text + "\n" + (here / "map_regions.inc").read_text()
    motion = "src/engine/actor/motion"
    staging = f"{motion}/actor_cell_staging.c"
    result[f"{motion}/walk_cells.h"] = (here / "walk_cells.h").read_text()
    result[f"{motion}/session_walk.h"] = (here / "session_walk.h").read_text()
    result[staging] = "\n".join(
        (
            source(decomp, revision, staging),
            (here / "walk.inc").read_text(),
            (here / "walk_steering.inc").read_text(),
        )
    )
    for path, signatures in (
        (
            f"{motion}/actor_snap_facing.c",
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
        text = source(decomp, revision, path)
        for signature in signatures:
            text = replace_handler(text, signature)
        if "MATCH " in text:
            raise ValueError(f"unhandled walk provider in {path}")
        result[path] = text
    return result


def formation_sources(replacements: dict[str, str], here: Path) -> None:
    area = "src/engine/area/encounter"
    replacements[f"{area}/area_encounter_check.c"] += (
        "\n" + (here / "formation.inc").read_text()
    )
    replacements[f"{area}/session_formation.h"] = (
        here / "session_formation.h"
    ).read_text()


def encounter_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    area = "src/engine/area/encounter"
    check = f"{area}/area_encounter_check.c"
    zone = f"{area}/area_encounter_zone.c"
    header = source(decomp, revision, "src/engine/slus/slus.h")
    bound = re.search(r"#define MAP_ZONE_COUNT\s+([0-9]+)", header)
    table = source(decomp, revision, "src/engine/slus/actor_owner_run_data_2.c")
    offsets = re.findall(r"&g_AreaEncounterZones\[(\d+)\]", table)
    if not bound or not offsets or max(map(int, offsets)) >= int(bound[1]):
        raise ValueError("invalid encounter zone storage")
    text = source(decomp, revision, check)
    for name in (
        "static u8* Area_EncounterFindZone",
        "void Area_EncounterRollThreshold",
        "s32 Area_EncounterCanStart",
    ):
        text = replace_handler(text, name)
    return {
        check: text + "\n" + bound[0] + "\n" + (here / "encounter.inc").read_text(),
        zone: replace_handler(
            source(decomp, revision, zone), "u8* Area_EncounterFindZoneOf"
        ),
        f"{area}/session_encounter.h": (here / "session_encounter.h").read_text(),
    }


def script_walk_sources(
    decomp: str, revision: str, replacements: dict[str, str], here: Path
) -> None:
    """Keep the original attachment, message and fade effects beside the route interpreter."""
    data = "src/engine/game/00/data.c"
    party = "src/engine/party/party"
    effects = source(decomp, revision, f"{party}/party_script_walk.c")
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
        tables = re.findall(pattern, replacements[data])
        if len(tables) != 1:
            raise ValueError(f"unexpected script handlers for {name}")
        replacements[data] = re.sub(pattern, "", replacements[data])
        dispatch.append(f"static const Callback script_{target}[] = {tables[0]};")
    replacements[f"{party}/session_script_walk.h"] = (
        here / "session_script_walk.h"
    ).read_text()
    replacements[f"{party}/party_leader.c"] += "\n".join(
        ["", *dispatch, (here / "script_walk.inc").read_text(), effects]
    )


def actor_sources(replacements: dict[str, str], here: Path) -> None:
    """Preserve the pinned dispatch order without writable function tables."""
    data = "src/engine/game/00/data.c"
    party = "src/engine/party/party"
    leader = f"{party}/party_leader.c"
    follower = f"{party}/party_follower.c"
    for path, role in ((leader, "Leader"), (follower, "Follower")):
        for name in (f"Update{role}", f"{role}Start", f"{role}Run"):
            replacements[path] = replace_handler(
                replacements[path], f"void Party_{name}"
            )
    replacements[leader] = replace_handler(
        replacements[leader], "void Party_LeaderIdle"
    )
    dispatch = []
    for group in ("Mode", "Step"):
        dispatch.append(
            f"static void field_{group.lower()}_dispatch(int follower, unsigned index) {{"
        )
        for role in ("Follower", "Leader"):
            name = f"g_Party{role}{group}Handlers"
            pattern = rf"Callback {name}\[\w+\]\s*=\s*\{{([^}}]+)\}};"
            tables = re.findall(pattern, replacements[data])
            if len(tables) != 1:
                raise ValueError(f"unexpected field handlers for {name}")
            replacements[data] = re.sub(pattern, "", replacements[data])
            if role == "Follower":
                dispatch.append("if (follower) {")
            dispatch.append("switch (index) {")
            for slot, token in enumerate(tables[0].strip().rstrip(",").split(",")):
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
    replacements[f"{party}/session_actor.h"] = (here / "session_actor.h").read_text()
    replacements[leader] += (
        "\n" + "\n".join(dispatch) + "\n" + (here / "field_actor.inc").read_text()
    )


def entry_sources(
    replacements: dict[str, str], decomp: str, revision: str, here: Path
) -> None:
    """Keep the five entry steps and their camera deltas beside Game_UpdateBattle."""
    data = "src/engine/game/00/data.c"
    pattern = r"Step2 s_BattleScrollCellSteps\[CAMERA_DIR_COUNT\]\s*=\s*([^;]+);"
    values = re.findall(pattern, replacements[data])
    if len(values) != 1:
        raise ValueError("unexpected battle camera step table")
    replacements[data] = re.sub(pattern, "", replacements[data])
    mode = "src/engine/state/mode"
    update = f"{mode}/game_update.c"
    replacements[update] = (
        source(decomp, revision, update)
        + f"\nstatic const Step2 entry_steps[CAMERA_DIR_COUNT] = {values[0]};\n"
        + (here / "battle_entry.inc").read_text()
    )
    replacements[f"{mode}/session_combat.h"] = (here / "session_combat.h").read_text()


def roster_sources(replacements: dict[str, str], here: Path) -> None:
    """The marker offsets are read only by the opening roll, beside the party order providers."""
    data = "src/engine/game/00/data.c"
    pattern = r"Cell2 s_BattleStartOffsets\[BATTLE_START_OFFSET_COUNT\]\s*=\s*([^;]+);"
    values = re.findall(pattern, replacements[data])
    if len(values) != 1:
        raise ValueError("unexpected battle start offset table")
    replacements[data] = re.sub(pattern, "", replacements[data])
    offsets = (
        f"static const Cell2 roster_offsets[BATTLE_START_OFFSET_COUNT] = {values[0]};\n"
    )
    replacements["src/engine/party/party/party_order.c"] += (
        "\n" + offsets + (here / "roster_swap.inc").read_text()
    )


def party_walk_sources(replacements: dict[str, str], here: Path) -> None:
    """Both walk decisions share the first movement tick and the leader's speed provider."""
    party = "src/engine/party/party"
    for role in ("Leader", "Follower"):
        path = f"{party}/party_{role.lower()}.c"
        replacements[path] = replace_handler(
            replacements[path], f"void Party_{role}Walk"
        )
    replacements[f"{party}/party_leader.c"] += (
        "\n" + (here / "party_walk.inc").read_text()
    )
    replacements[f"{party}/session_party_walk.h"] = (
        here / "session_party_walk.h"
    ).read_text()


def arrival_sources(replacements: dict[str, str], here: Path) -> None:
    """Keep the timer in field.inc and both arrival handlers beside the walk providers."""
    idle = "src/engine/area/map/area_idle_actor.c"
    remaining = replace_handler(replacements[idle], "void Area_UpdateIdleActor")
    if "MATCH " in remaining:
        raise ValueError("unexpected remaining idle actor handler")
    replacements[idle] = remaining
    motion = "src/engine/actor/motion"
    staging = f"{motion}/actor_cell_staging.c"
    replacements[staging] = replace_handler(
        replacements[staging],
        "void Actor_EndFieldStep",
        '#include "engine/party/party/session_field.h"\n'
        + (here / "walk_arrival.inc").read_text(),
    )
    replacements[f"{motion}/session_arrival.h"] = (
        here / "session_arrival.h"
    ).read_text()


def walk_cell_sources(
    replacements: dict[str, str], decomp: str, revision: str, here: Path
) -> None:
    """Project the original scratch layout onto the per-world terrain policy."""
    party = "src/engine/party/party"
    walk = f"{party}/party_field_walk.c"
    text = source(decomp, revision, walk)
    for signature in (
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
    ):
        text = replace_handler(text, signature)
    if "MATCH " in text:
        raise ValueError("unhandled party walk provider")
    # Keep one overlay unit for the movement and damage projections.
    replacements[walk] = text[: text.index("#define PARTY_WALK_CELL_3_COUNT")]
    layout = "\n".join(
        line
        for line in text.splitlines()
        if line.startswith(("#define PARTY_WALK_CELL_", "#define PAD_"))
    )
    replacements[f"{party}/party_walk_start.c"] += "\n".join(
        (
            "\n" + layout,
            (here / "walk_cells.inc").read_text(),
            (here / "walk_dispatch.inc").read_text(),
            (here / "walk_sample.inc").read_text(),
            (here / "walk_damage.inc").read_text(),
        )
    )
    for header in ("walk_cells.h", "walk_dispatch.h"):
        replacements[f"{party}/{header}"] = (here / header).read_text()

    data = "src/engine/game/00/data.c"
    table = (
        r"Callback g_PartyFloorDamageStepHandlers\[PARTY_FLOOR_DAMAGE_STEP_COUNT\]\s*=\s*"
        r"\{\s*Party_FloorDamageStart,\s*Party_FloorDamageBlink\s*\};"
    )
    replacements[data], removed = re.subn(table, "", replacements[data])
    if removed != 1:
        raise ValueError("unexpected floor damage dispatch")


def jump_sources(
    replacements: dict[str, str], decomp: str, revision: str, here: Path
) -> None:
    party = "src/engine/party/party"
    path = f"{party}/party_jump.c"
    phases = ["Start", "Launch", "Travel", "Fall", "Land"]
    text = source(decomp, revision, path)
    for step in ["Update", *phases]:
        text = replace_handler(text, f"void Party_Jump{step}")
    if "MATCH " in text:
        raise ValueError("unhandled jump provider")
    replacements[path] = text
    data = "src/engine/game/00/data.c"
    table = r"Callback g_PartyJumpStepHandlers\[PARTY_JUMP_STEP_COUNT\][^;]+;"
    rows = re.findall(table, replacements[data])
    if len(rows) != 1 or re.findall(r"Party_Jump(\w+)", rows[0]) != phases:
        raise ValueError("unexpected jump dispatch")
    replacements[data] = re.sub(table, "", replacements[data])
    replacements[f"{party}/party_walk_start.c"] += (
        "\n" + (here / "jump.inc").read_text()
    )
    replacements[f"{party}/session_jump.h"] = (here / "session_jump.h").read_text()


def contact_sources(replacements: dict[str, str], here: Path) -> None:
    """Preserve the pinned leader choices without the writable route table."""
    data = "src/engine/game/00/data.c"
    pattern = r"u8 s_RouteSlotAlternates\[CHAR_ID_SLOT_COUNT\]\s*=\s*([^;]+);"
    values = re.findall(pattern, replacements[data])
    if len(values) != 1:
        raise ValueError("unexpected route slot table")
    replacements[data] = re.sub(pattern, "", replacements[data])
    mode = "src/engine/state/mode"
    requests = f"{mode}/game_action_requests.c"
    text = replacements[requests]
    for signature in (
        "bool Game_RequestPersonalAction",
        "bool Game_RequestRockKick",
        "bool Game_RequestGarrPush",
        "static void Game_StartInteract",
    ):
        text = replace_handler(text, signature)
    body = f"static const u8 contact_alternate[CHAR_ID_SLOT_COUNT] = {values[0]};\n"
    replacements[requests] = replace_handler(
        text, "bool Game_RequestInteract", body + (here / "contact.inc").read_text()
    )
    replacements[f"{mode}/session_contact.h"] = (here / "session_contact.h").read_text()


def velocity_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    area = "src/engine/area/map"
    walk = f"{area}/area_walk.c"
    corners = f"{area}/area_cell_corners.c"
    text = source(decomp, revision, walk)
    for name in ("Area_RunWalk", "Area_SetWalkVelocity", "Area_ScrollUpdateWalk"):
        text = replace_handler(text, f"void {name}")
    return {
        walk: text + "\n" + (here / "walk_velocity.inc").read_text(),
        corners: replace_handler(
            source(decomp, revision, corners), "void Area_CheckWalkStepHeight"
        ),
        f"{area}/session_walk.h": (here / "session_walk.h").read_text(),
    }


def camera_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    """Keep the original game clock and replace the mutable scene camera dispatch table."""
    result = {}
    mode = "src/engine/state/mode"
    clock = f"{mode}/game_clock.c"
    text = source(decomp, revision, clock)
    orbit = text.index("MATCH void Game_CameraOrbitByPad(")
    if (
        text[orbit:].count("MATCH ") != 2
        or "Game_EaseCameraToRest(" not in text[orbit:]
    ):
        raise ValueError("unexpected camera functions")
    result[clock] = text[:orbit] + (here / "orbit.inc").read_text()
    result[f"{mode}/session_orbit.h"] = (here / "session_orbit.h").read_text()
    data = "src/engine/game/00/data.c"
    text = source(decomp, revision, data)
    table = (
        r"Callback g_GameSceneCameraStepHandlers\[GAME_SCENE_CAMERA_STEP_COUNT\]\s*=\s*"
        r"\{\s*Game_RunScene,\s*Game_SceneCameraOrbit,\s*Game_SceneCameraEnd\s*\};"
    )
    result[data], count = re.subn(table, "", text)
    if count != 1:
        raise ValueError("unexpected camera handler table")
    return result


def battle_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    """Keep the original boss registration, enemy task tables and field return."""
    entry = "src/engine/state/battle"
    encounter = f"{entry}/game_battle_start.c"
    bridge = (here / "session_battle.h").read_text()
    hooks = (here / "whelp_battle.inc").read_text()
    placement = replace_handler(
        source(decomp, revision, encounter), "static void Game_BattleSetEncounterSpot"
    )
    result = {
        f"{entry}/session_battle.h": bridge,
        f"{entry}/session_formation.h": (here / "session_formation.h").read_text(),
        encounter: replace_handler(
            placement,
            "void Game_BattleStartEncounter",
            (here / "battle_party.inc").read_text(),
        )
        + "\n"
        + (here / "scripted.inc").read_text(),
    }
    for unit, name, pair in (
        ("boss001/13/boss001_13.c", "Battle", "WHELP_GARY_MOGU"),
        ("boss004/13/battle_hooks.c", "MinerEngineer", "WHELP_MINER_ENGINEER"),
        ("boss004/13/battle_hooks2.c", "EngineerForeman", "WHELP_ENGINEER_FOREMAN"),
        ("boss004/13/battle_hooks3.c", "MinerForeman", "WHELP_MINER_FOREMAN"),
    ):
        path = f"src/overlays/boss/{unit}"
        event = f"static u8 Boss_Run{name}Event"
        ending = f"static void Boss_Choose{name}Ending"
        text = replace_handler(
            source(decomp, revision, path),
            event,
            hooks
            + f"\nMATCH {event}(u32 mode) {{ return session_whelp_event(mode, {pair}); }}",
        )
        result[path] = replace_handler(
            text, ending, f"MATCH {ending}(void) {{ session_whelp_finish({pair}); }}"
        )
        result[Path(path).with_name("session_battle.h").as_posix()] = bridge
    # Worker and Operator interrupt Breath with a message and a timed field return.
    train = "src/overlays/boss/boss007/16"
    script = f"{train}/boss007_16.c"
    text = replace_handler(
        source(decomp, revision, script), "static void Boss_ChooseBattleEnding"
    )
    result[script] = replace_handler(
        text,
        "static u8 Boss_RunBattleEvent",
        hooks + "\n" + (here / "capture.inc").read_text(),
    )
    result[f"{train}/session_battle.h"] = bridge
    return result


def combat_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    """Leave hooks and RNG in the original callers on both battle overlays."""
    character = "src/engine/party/character"
    stats = f"{character}/char_stats_add.c"
    result = {
        stats: source(decomp, revision, stats)
        + "\n"
        + (here / "vitals.inc").read_text(),
        f"{character}/vitals.h": (here / "vitals.h").read_text(),
    }
    party = "src/engine/party/party"
    walk = f"{party}/party_walk_start.c"
    text = source(decomp, revision, walk)
    for handler in (
        "FloorDamageUpdate",
        "FloorDamageApply",
        "SetFieldFlagsByStatus",
        "TickPoison",
        "TickConfusion",
        "RegenHPByEquipment",
    ):
        text = replace_handler(text, f"void Party_{handler}")
    result[walk] = text + "\n" + (here / "field_health.inc").read_text()
    # Immutable input tables. Per-world field rules can change the damage
    # without editing the shared palette and terrain definitions.
    for name in ("game_00.h", "s_FairyConstructionThresholds.c"):
        path = f"src/engine/game/00/{name}"
        table = source(decomp, revision, path)
        table, found = re.subn(
            r"(FloorDamageColors|FloorDamages|PaletteColors)( +g_Party(?:Floor)?Damage\w*)",
            r"const \1\2",
            table,
        )
        if found != 3:
            raise ValueError(f"unexpected floor effect tables in {path}")
        result[path] = table
    result[f"{party}/vitals.h"] = result[f"{character}/vitals.h"]
    for unit, adapter, signatures in (
        (
            "03/battle_damage",
            "party_damage",
            ("static u32 Battle_CalcPartyDefense", "void Battle_SetPoisonDamage"),
        ),
        (
            "03/battle_turn_order",
            "ex_turn",
            (
                "static u8 Battle_IsPartyAgilityHigh",
                "static u8 Battle_IsEnemyAgilityHigh",
            ),
        ),
        ("15/battle_escape", "escape", ("static u8 Battle_CalcEscapeChance",)),
    ):
        path = f"src/overlays/battle/battle/{unit}.c"
        text = source(decomp, revision, path)
        for signature in signatures:
            text = replace_handler(text, signature)
        result[path] = text + "\n" + (here / f"{adapter}.inc").read_text()
        header = Path(path).with_name("session_combat.h")
        result[header.as_posix()] = (here / header.name).read_text()
    return result


def load_sources(decomp: str, revision: str, here: Path, menu: str) -> dict[str, str]:
    """Route Continue commands after card I/O and before the original effects."""
    replacements = {}
    characters = f"{menu}/new_game_characters.c"
    storage = source(decomp, revision, characters)
    load = f"{menu}/menu_load_game.c"
    header = f"{menu}/start_08.h"
    # Both menu overlays read the original filename pattern. Nothing writes it.
    declaration = "extern char g_SaveFileNameFormat[SAVE_CARD_FILENAME_FORMAT_SIZE];"
    declarations = source(decomp, revision, header)
    if declarations.count(declaration) != 1:
        raise ValueError("unexpected card filename declaration")
    replacements[header] = declarations.replace(
        declaration, declaration.replace("extern char", "extern const char")
    )
    body, count = re.subn(
        r"^char g_SaveFileNameFormat\[",
        "const char g_SaveFileNameFormat[",
        source(decomp, revision, load),
        flags=re.MULTILINE,
    )
    if count != 1:
        raise ValueError("missing card filename format")
    # Resolve the original order once. Keep the table read-only and local to dispatch.
    table = re.search(
        r"Callback g_MenuLoadGameStepHandlers\[MENU_LOAD_GAME_STEP_COUNT\]\s*=\s*\{([^}]+)\};",
        storage,
    )
    if not table:
        raise ValueError("missing Continue dispatch")
    handlers = [key.strip() for key in table[1].split(",")]
    expected = [
        "Menu_LoadGame" + name
        for name in (
            "FadeIn",
            "HeaderIn",
            "ShowChecking",
            "ScanCards",
            "CardPanelIn",
            "ChooseCard",
            "ReadDirectory",
            "CardPanelOut",
            "SlotsIn",
            "ChooseSlot",
            "Confirm",
            "SlotsOut",
            "ReportStatus",
            "ShowMessage",
            "FadeOut",
        )
    ]
    expected.insert(11, "SAVE_RunLoadVerify")
    expected.append("SAVE_RunLoadRestore")
    if handlers != expected:
        raise ValueError("unexpected Continue dispatch order")
    replacements[characters] = storage[: table.start()] + storage[table.end() :]
    text = replace_handler(
        body,
        "void Menu_UpdateLoadGame",
        "MATCH void Menu_UpdateLoadGame(void) {\n"
        "    static const Callback steps[] = {" + table[1] + "};\n"
        "    _Static_assert(sizeof(steps) / sizeof(*steps) == MENU_LOAD_GAME_STEP_COUNT, "
        '"Continue dispatch size mismatch");\n'
        "    const unsigned step = g_MenuCampStep;\n"
        "    if (step < sizeof(steps) / sizeof(steps[0])) steps[step]();\n}",
    )
    for name in ("ChooseSlot", "ScanCards", "Confirm", "ReportStatus"):
        text = replace_handler(text, f"void Menu_LoadGame{name}")
    for name in ("Verify", "Restore"):
        text = replace_handler(text, f"void SAVE_RunLoad{name}")
    replacements[load] = replace_handler(
        text,
        "void Menu_LoadGameChooseCard",
        (here / "load_menu.inc").read_text()
        + "\n"
        + (here / "save_record.inc").read_text(),
    )
    return replacements


def fairy_sources(decomp: str, revision: str) -> dict[str, str]:
    """Keep the native interior aliases as fallback values for Fairy Village hooks."""
    folder = "src/overlays/commu/commu00/00"
    header = f"{folder}/commu00_00.h"
    reader = f"{folder}/fairy_village.c"
    declarations = source(decomp, revision, header)
    body = source(decomp, revision, reader)
    # The emitter defines these aliases after including the header. Bind each
    # read at the use site so its default still expands to the original offset.
    for table in (
        "g_FairyCultureThresholds",
        "g_FairyJobProgressCaps",
        "g_FairyMusicLevelCaps",
    ):
        binding = re.compile(
            rf"^ +#define +{table} +(HOOK_TABLE_PTR\([^()]+, {table}\))\n", re.MULTILINE
        )
        hooks = binding.findall(declarations)
        if len(hooks) != 1 or not re.search(rf"\b{table}\s*\[", body):
            raise ValueError(f"unexpected Fairy Village binding for {table}")
        declarations = binding.sub("", declarations)
        # Also bind reads through pointers. The source declares these symbols
        # only in the header, so every occurrence here consumes a table.
        body = re.sub(rf"\b{table}\b", hooks[0], body)
    return {header: declarations, reader: body}


def victory_sources(decomp: str, revision: str, here: Path) -> dict[str, str]:
    """The two reward counters share timing. Retain the original effect and draw order."""
    folder = "src/overlays/battle/batl_end/00"
    path = f"{folder}/battle_victory.c"
    header = f"{folder}/batl_end_00.h"
    text = source(decomp, revision, path)
    declarations = source(decomp, revision, header)
    table = r"Callback( +g_BattleVictory\w+Handlers\[)"
    for target in (text, declarations):
        if len(re.findall(table, target)) != 4:
            raise ValueError("unexpected victory dispatch tables")
    text = re.sub(table, r"const Callback\1", text)
    declarations = re.sub(table, r"const Callback\1", declarations)
    text = replace_handler(text, "static void Battle_PayRewardZenny")
    text = replace_handler(
        text, "static void Battle_VictoryExpGive", (here / "rewards.inc").read_text()
    )
    for reward in ("exp", "zenny"):
        prefix = "(u32)" if reward == "zenny" else ""
        amount = f"{prefix}g_Battle.outcome.reward_{reward}"
        counter = f"""if ({amount} < 30) {{
        g_Battle.step_counter = 1;
    }} else {{
        g_Battle.step_counter = {amount} / 30;
    }}"""
        if text.count(counter) != 1:
            raise ValueError(f"unexpected {reward} reward counter")
        text = text.replace(
            counter, f"g_Battle.step_counter = (u16)session_reward_step({amount});"
        )
    return {
        path: '#include "session_inventory.h"\n' + text,
        header: declarations,
        f"{folder}/session_inventory.h": (here / "session_inventory.h").read_text(),
    }


def install(decomp: str, revision: str, enhanced: str, host_revision: str) -> None:
    game = Path(f"decomp-{revision}")
    host = Path(f"enhanced-{host_revision}")
    header = "src/console/bus/console.h"
    console = source(enhanced, host_revision, header)
    anchor = "struct Console\n{"
    if console.count(anchor) != 1:
        raise ValueError("unexpected console declaration")
    console = "namespace bof3 { struct SessionControls; }\n" + console.replace(
        anchor, anchor + "\n    const bof3::SessionControls* controls = nullptr;"
    )
    publish(host / header, console)

    # Read the pin every time. Never transform an already adapted source.
    files = subprocess.check_output(
        [
            "git",
            "--no-replace-objects",
            "-C",
            decomp,
            "grep",
            "-l",
            "-E",
            "g_InputRepeat(Delay|Buttons)",
            revision,
            "--",
            "src/*.c",
        ],
        text=True,
    )
    query = "src/engine/input/pad/input_repeated_buttons.c"
    frontend = "src/overlays/title/game/01/frontend.c"
    replacements = {frontend: title_frontend(source(decomp, revision, frontend))}
    menu = "src/overlays/menu/start/08"
    here = Path(__file__).parent
    shop = "src/overlays/menu/shop/00"
    replacements.update(fairy_sources(decomp, revision))
    replacements.update(victory_sources(decomp, revision, here))
    items = "src/engine/party/item"
    record = f"{items}/item_record.c"
    replacements[record] = (
        source(decomp, revision, record)
        + '\n#include "hooks/mods.h"\n#include "platform/item.h"\n'
        + (here / "inventory.inc").read_text()
        + "\n"
        + (here / "wallet.inc").read_text()
    )
    replacements[f"{items}/session_inventory.h"] = (
        here / "session_inventory.h"
    ).read_text()
    characters = "src/engine/party/character"
    abilities = f"{characters}/char_abilities.c"
    replacements[abilities] = replace_handler(
        source(decomp, revision, abilities),
        "u8* Char_GetAbilities",
        '#include "hooks/mods.h"\n' + (here / "ability.inc").read_text(),
    )
    replacements[f"{characters}/ability_session.h"] = (
        here / "ability_session.h"
    ).read_text()
    prices = f"{shop}/shop.c"
    text = source(decomp, revision, prices)
    for signature in (
        "static void Shop_PickPricePercent",
        "s32 Shop_ApplyPercent",
        "u32 Shop_GetSellPrice",
        "void Shop_BuyConfirm",
        "void Shop_SellConfirm",
    ):
        text = replace_handler(text, signature)
    replacements[prices] = text + "\n" + (here / "shop.inc").read_text()
    replacements[f"{shop}/session_shop.h"] = (here / "session_shop.h").read_text()
    replacements.update(combat_sources(decomp, revision, here))
    replacements.update(chapter_sources(decomp, revision, here))
    replacements.update(cedar_sources(decomp, revision, here))
    replacements.update(field_sources(decomp, revision, here))
    party_walk_sources(replacements, here)
    replacements.update(encounter_sources(decomp, revision, here))
    formation_sources(replacements, here)
    arrival_sources(replacements, here)
    replacements.update(velocity_sources(decomp, revision, here))
    replacements.update(battle_sources(decomp, revision, here))
    replacements.update(camera_sources(decomp, revision, here))
    actor_sources(replacements, here)
    script_walk_sources(decomp, revision, replacements, here)
    entry_sources(replacements, decomp, revision, here)
    roster_sources(replacements, here)
    contact_sources(replacements, here)
    walk_cell_sources(replacements, decomp, revision, here)
    jump_sources(replacements, decomp, revision, here)
    replacements[f"{menu}/session_menu.h"] = (here / "session_menu.h").read_text()
    replacements.update(load_sources(decomp, revision, here, menu))
    camp = f"{menu}/menu_camp.c"
    text = source(decomp, revision, camp)
    start = text.index("MATCH void Menu_CampChoiceScanCards(")
    end = text.index("MATCH void Menu_UpdateCamp(", start)
    replacements[camp] = (
        text[:start] + (here / "menu.inc").read_text() + "\n" + text[end:]
    )
    # The START overlay keeps one exit callback. Its decisions now come from the title choice.
    replacements[camp] += "\n" + (here / "menu_exit.inc").read_text()
    screen = f"{menu}/menu_camp_screen.c"
    text = source(decomp, revision, screen)
    start = text.index("MATCH static u8 Menu_RollSum(")
    end = text.index("MATCH s32 Menu_ScanSaveCards(", start)
    if (
        text[start:end].count("MATCH ") != 2
        or "Menu_RollPanelIcons(" not in text[start:end]
    ):
        raise ValueError("unexpected panel roll functions")
    replacements[screen] = text[:start] + text[end:]
    name = f"{menu}/menu_name_entry.c"
    text = source(decomp, revision, name)
    start = text.index("MATCH void Menu_NameEntryPick(")
    end = text.index("MATCH void Menu_NameEntryEnd(", start)
    text = text[:start] + (here / "picker.inc").read_text() + "\n" + text[end:]
    anchor = "    Party_InitDefaults();"
    if text.count(anchor) != 1:
        raise ValueError("unexpected name entry initializer")
    replacements[name] = '#include "session_menu.h"\n' + text.replace(
        anchor,
        anchor + "\n    session_name_reset(g_NameEntryDraft, CHARACTER_NAME_LENGTH);",
    )
    # Compile only the effect adapter beside the live room and quake tables.
    scenario = "src/overlays/scenario/scena00/00"
    frame = f"{scenario}/scene_frame.c"
    entry_header = (here / "session_entry.h").read_text()
    replacements[f"{menu}/session_entry.h"] = entry_header
    replacements[f"{scenario}/session_entry.h"] = entry_header
    # Keep the trigger beside the dispatch table to validate the requested scene.
    replacements[frame] = "\n".join(
        (
            replace_handler(
                source(decomp, revision, frame),
                "static void Scene_ModeStart",
                (here / "first_area.inc").read_text(),
            ),
            (here / "whelp.inc").read_text(),
            (here / "train.inc").read_text(),
            (here / "mine_trigger.inc").read_text(),
        )
    )
    replacements[f"{scenario}/session_whelp.h"] = (here / "session_whelp.h").read_text()
    triggers = f"{scenario}/scenario_triggers.c"
    text = replace_handler(
        source(decomp, revision, triggers), "s8 Scene_TestStepTrigger"
    )
    text = replace_handler(text, "static void Scene_RockTrainCage")
    declaration = "static void Scene_RockTrainCage(void);"
    if text.count(declaration) != 1:
        raise ValueError("unexpected cage rocking declaration")
    replacements[triggers] = replace_handler(
        text.replace(declaration, ""),
        "void Scene_RunCageEscape",
        (here / "cage.inc").read_text(),
    )
    replacements[f"{scenario}/session_cage.h"] = (here / "session_cage.h").read_text()
    woods = "src/overlays/scenario/scena01/00"
    replacements[f"{woods}/session_woods.h"] = (here / "session_woods.h").read_text()
    triggers = f"{woods}/scenario_triggers.c"
    text = replace_handler(
        source(decomp, revision, triggers), "s8 Scene_CheckWoodsCell"
    )
    text = replace_handler(text, "s32 Scene_BunyanPlateBegin")
    text = replace_handler(text, "void Scene_InitOpeningParty")
    text = replace_handler(text, "void Scene_SetPartyRyuTeepoRei")
    replacements[triggers] = replace_handler(
        text, "s8 Scene_StartPositionEvent", (here / "woods.inc").read_text()
    )
    # Both original cell records point to the same plate event, now a world rule.
    tables = f"{woods}/overlay_data_2.c"
    text = source(decomp, revision, tables)
    start = text.index("u8 g_SceneWoodsCellTriggers[")
    end = text.index("\n};", start) + 3
    if (
        text[start:end].count("Scene_BunyanPlateBegin") != 2
        or text[start:end].count(";") != 2
    ):
        raise ValueError("unexpected woods cell handlers")
    replacements[tables] = text[:start] + text[end:]
    config = f"{menu}/menu_config.c"
    text = source(decomp, revision, config)
    start = text.index("MATCH void Menu_ConfigChooseHeader(")
    end = text.index("MATCH void Menu_ConfigClose(", start)
    # Both the new game fade and the Camp slide finish by opening the same header.
    opening = text[:start]
    anchor = "        g_MenuPhaseState += 1;"
    if opening.count(anchor) != 2:
        raise ValueError("unexpected configuration menu initializer")
    opening = opening.replace(anchor, anchor + "\n        session_begin_config();")
    slide = text.index("MATCH void Menu_ConfigSlideOut(", end)
    if text[slide:].count("MATCH ") != 1:
        raise ValueError("unexpected configuration close handler")
    replacements[config] = (
        "static void session_begin_config(void);\n"
        + opening
        + (here / "config.inc").read_text()
        + "\n"
        + text[end:slide]
        + '#include "hooks/mods.h"\n'
        + (here / "new_game.inc").read_text()
    )
    for entry in files.splitlines():
        path = entry.split(":", 1)[1]
        text = source(decomp, revision, path)
        if path == query:
            signature = "MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {"
            if text.count(signature) != 1 or text.count("MATCH ") != 1:
                raise ValueError("unexpected repeat implementation")
            text = (
                text.split(signature)[0]
                + """extern int session_repeat(unsigned held, unsigned pressed);
MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {
    return session_repeat(g_PadStates[0].held, button_mask & HALF_MASK);
}
"""
            )
        else:
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;\s*g_InputRepeatDelay\s*=\s*0u?;",
                "session_repeat_reset(1);",
                text,
            )
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;", "session_repeat_reset(0);", text
            )
            if "g_InputRepeat" in text or "session_repeat_reset(" not in text:
                raise ValueError(f"unhandled repeat state access in {path}")
            text = "extern void session_repeat_reset(int clear_delay);\n" + text
        replacements[path] = text
    if query not in replacements:
        raise ValueError("repeat input source missing")
    # The Diary also clears input repeat on exit. Keep the transformed reset.
    diary = f"{shop}/menu_inn_save.c"
    replacements[diary] = diary_source(replacements[diary], here)
    replacements[f"{shop}/session_diary.h"] = (here / "session_diary.h").read_text()
    slots = f"{shop}/menu_save_slots.c"
    replacements[slots] = replace_handler(
        source(decomp, revision, slots),
        "void SAVE_BuildSlotImage",
        (here / "write_record.inc").read_text(),
    )
    replacements[f"{shop}/session_menu.h"] = (here / "session_menu.h").read_text()
    for path, text in replacements.items():
        publish(game / path, text)


if __name__ == "__main__":
    install(*sys.argv[1:])
