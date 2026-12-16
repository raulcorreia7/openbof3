"""Area entry, scene triggers, camera and personal actions."""

from . import (
    DATA,
    MENU,
    MODE,
    Projection,
    bridge,
    remove_handlers,
    replace_handler,
)


def chapter(out: Projection) -> None:
    """Commit a deferred chapter change after the map is ready and before its setup stream."""
    path = f"{MODE}/game_area_change.c"
    text = out.source(path)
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
    out.files[path] = text[:entry] + bridge("chapter.inc") + "\n" + text[entry:]
    out.headers(MODE, "session_chapter.h", "session_whelp.h")


def cedar(out: Projection) -> None:
    scenario = "src/overlays/scenario/scena01/00"
    frame = f"{scenario}/scene_frame.c"
    text = out.source(frame)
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
    text = replace_handler(text, "void Scene_RunYraallAmbush", bridge("ambush.inc"))
    text = text.replace(anchor, bridge("cedar.inc") + "\n" + anchor)
    out.files[frame] = text
    out.headers(scenario, "session_cedar.h")


def world_map(out: Projection) -> None:
    requests = f"{MODE}/game_action_requests.c"
    out.headers(MODE, "session_world.h")
    out.files[requests] = (
        replace_handler(out.source(requests), "bool Game_TryWorldMapExit")
        + '\n#include "hooks/mods.h"\n'
        + bridge("world_map.inc")
    )
    maps = "src/engine/worldmap"
    path = f"{maps}/worldmap.c"
    text = remove_handlers(
        out.source(path),
        "u8 WorldMap_FindRegion",
        "WorldMapPoint* WorldMap_GetPoints",
        "void WorldMap_StepWalk",
        "void WorldMap_StepEntry",
        "void WorldMap_StepFlock",
        "void WorldMap_StepScript",
        "void WorldMap_DrawClouds",
    )
    out.files[f"{maps}/session_world.h"] = out.files[f"{MODE}/session_world.h"]
    out.files[path] = text + "\n" + bridge("map_regions.inc")


def camera(out: Projection) -> None:
    """Keep the original game clock and replace the mutable scene camera dispatch table."""
    clock = f"{MODE}/game_clock.c"
    text = out.source(clock)
    orbit = text.index("MATCH void Game_CameraOrbitByPad(")
    if (
        text[orbit:].count("MATCH ") != 2
        or "Game_EaseCameraToRest(" not in text[orbit:]
    ):
        raise ValueError("unexpected camera functions")
    out.files[clock] = text[:orbit] + bridge("orbit.inc")
    out.headers(MODE, "session_orbit.h")
    out.files[DATA] = out.source(DATA)
    table = (
        r"Callback g_GameSceneCameraStepHandlers\[GAME_SCENE_CAMERA_STEP_COUNT\]\s*=\s*"
        r"\{\s*Game_RunScene,\s*Game_SceneCameraOrbit,\s*Game_SceneCameraEnd\s*\};"
    )
    out.take_table(table, "camera handler table")


def contact(out: Projection) -> None:
    """Preserve the pinned leader choices without the writable route table."""
    pattern = r"u8 s_RouteSlotAlternates\[CHAR_ID_SLOT_COUNT\]\s*=\s*([^;]+);"
    alternate = out.take_table(pattern, "route slot table")
    requests = f"{MODE}/game_action_requests.c"
    text = remove_handlers(
        out.files[requests],
        "bool Game_RequestPersonalAction",
        "bool Game_RequestRockKick",
        "bool Game_RequestGarrPush",
        "static void Game_StartInteract",
    )
    body = f"static const u8 contact_alternate[CHAR_ID_SLOT_COUNT] = {alternate};\n"
    out.files[requests] = replace_handler(
        text, "bool Game_RequestInteract", body + bridge("contact.inc")
    )
    out.headers(MODE, "session_contact.h")


def opening(out: Projection) -> None:
    # Compile only the effect adapter beside the live room and quake tables.
    scenario = "src/overlays/scenario/scena00/00"
    frame = f"{scenario}/scene_frame.c"
    entry_header = bridge("session_entry.h")
    out.files[f"{MENU}/session_entry.h"] = entry_header
    out.files[f"{scenario}/session_entry.h"] = entry_header
    # A new room can start at exactly the same cursor as the last active room.
    text = out.source(frame)
    entered = "    g_ScenarioMode = 2;"
    if text.count(entered) != 1:
        raise ValueError("unexpected SCENA00 area entry")
    text = text.replace(entered, "    session_whelp_reset();\n" + entered)
    # Keep the trigger beside the dispatch table to validate the requested scene.
    out.files[frame] = "\n".join(
        (
            replace_handler(
                text,
                "static void Scene_ModeStart",
                bridge("first_area.inc"),
            ),
            bridge("whelp.inc", "train.inc", "mine_trigger.inc"),
        )
    )
    out.headers(scenario, "session_whelp.h")
    triggers = f"{scenario}/scenario_triggers.c"
    text = replace_handler(out.source(triggers), "s8 Scene_TestStepTrigger")
    text = replace_handler(text, "static void Scene_RockTrainCage")
    declaration = "static void Scene_RockTrainCage(void);"
    if text.count(declaration) != 1:
        raise ValueError("unexpected cage rocking declaration")
    out.files[triggers] = replace_handler(
        text.replace(declaration, ""),
        "void Scene_RunCageEscape",
        bridge("cage.inc"),
    )
    out.headers(scenario, "session_cage.h")
    woods = "src/overlays/scenario/scena01/00"
    out.headers(woods, "session_woods.h")
    triggers = f"{woods}/scenario_triggers.c"
    text = remove_handlers(
        out.source(triggers),
        "s8 Scene_CheckWoodsCell",
        "s32 Scene_BunyanPlateBegin",
        "void Scene_InitOpeningParty",
        "void Scene_SetPartyRyuTeepoRei",
    )
    out.files[triggers] = replace_handler(
        text, "s8 Scene_StartPositionEvent", bridge("woods.inc")
    )
    # Both original cell records point to the same plate event, now a world rule.
    tables = f"{woods}/overlay_data_2.c"
    text = out.source(tables)
    start = text.index("u8 g_SceneWoodsCellTriggers[")
    end = text.index("\n};", start) + 3
    if (
        text[start:end].count("Scene_BunyanPlateBegin") != 2
        or text[start:end].count(";") != 2
    ):
        raise ValueError("unexpected woods cell handlers")
    out.files[tables] = text[:start] + text[end:]


def ripple(out: Projection) -> None:
    """Preserve the last halfword of the original scene's contiguous shift."""
    folder = "src/overlays/scenario/scena08/00"
    path = f"{folder}/scene_frame.c"
    text = out.source(path)
    owner = out.source(f"{folder}/overlay_data_2.c")
    shift = "    count = SCENA08_RIPPLE_WAVE_SHIFT_START;"
    if (
        "scena08_00_data[SCENE_RODATA_FILL_BYTES]" not in owner
        or text.count(shift) != 1
    ):
        raise ValueError(
            "review the pinned ripple buffer and its trailing camera bytes"
        )
    out.files[path] = text.replace(shift, bridge("ripple.inc") + shift)
