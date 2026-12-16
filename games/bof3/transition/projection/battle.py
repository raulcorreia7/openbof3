"""Battle rewards, combat, encounter selection, scripted opponents and camera entry."""

import re
from pathlib import Path

from . import (
    MODE,
    PARTY,
    Projection,
    bridge,
    remove_handlers,
    replace_handler,
)


def victory(out: Projection) -> None:
    """The two reward counters share timing. Retain the original effect and draw order."""
    folder = "src/overlays/battle/batl_end/00"
    path = f"{folder}/battle_victory.c"
    header = f"{folder}/batl_end_00.h"
    text = out.source(path)
    declarations = out.source(header)
    table = r"Callback( +g_BattleVictory\w+Handlers\[)"
    for target in (text, declarations):
        if len(re.findall(table, target)) != 4:
            raise ValueError("unexpected victory dispatch tables")
    text = re.sub(table, r"const Callback\1", text)
    declarations = re.sub(table, r"const Callback\1", declarations)
    text = replace_handler(text, "static void Battle_PayRewardZenny")
    text = replace_handler(
        text, "static void Battle_VictoryExpGive", bridge("rewards.inc")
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
    out.files[path] = '#include "session_inventory.h"\n' + text
    out.files[header] = declarations
    out.headers(folder, "session_inventory.h")


def effects(out: Projection) -> None:
    """Replace shared definitions in place, keeping each image's callback names."""
    folder = "src/overlays/bmagic/shared"
    header = '#include "effect_clock.h"\n'
    # Keep all callers of the countdown macro on the same release policy.
    path = f"{folder}/Effect_TickOnTimerZero.inc.c"
    countdown, *handlers = bridge("effect_clock.inc").split("\nMATCH ")
    text = out.source(path)
    start = text.index("#define BMAGIC_TICK_ON_TIMER_ZERO(step)")
    end = text.index("\n\n", start)
    out.files[path] = header + text[:start] + countdown.rstrip() + text[end:]
    for body in handlers:
        signature = body[: body.index("(void)")]
        unit = (
            "CountUpSteps"
            if signature.startswith("static ")
            else signature.removeprefix("void Effect_")
        )
        path = f"{folder}/Effect_{unit}.inc.c"
        if path not in out.files:
            out.files[path] = header + out.source(path)
        out.files[path] = replace_handler(out.files[path], signature, "MATCH " + body)
    out.headers(folder, "effect_clock.h")


def combat(out: Projection) -> None:
    """Leave hooks and RNG in the original callers on both battle overlays."""
    effects(out)
    character = "src/engine/party/character"
    stats = f"{character}/char_stats_add.c"
    out.files[stats] = out.source(stats) + "\n" + bridge("vitals.inc")
    out.headers(character, "vitals.h")
    walk = f"{PARTY}/party_walk_start.c"
    text = out.source(walk)
    for handler in (
        "FloorDamageUpdate",
        "FloorDamageApply",
        "SetFieldFlagsByStatus",
        "TickPoison",
        "TickConfusion",
        "RegenHPByEquipment",
    ):
        text = replace_handler(text, f"void Party_{handler}")
    out.files[walk] = text + "\n" + bridge("field_health.inc")
    # Immutable input tables. Per-world field rules can change the damage
    # without editing the shared palette and terrain definitions.
    for name in ("game_00.h", "s_FairyConstructionThresholds.c"):
        path = f"src/engine/game/00/{name}"
        table = out.source(path)
        table, found = re.subn(
            r"(FloorDamageColors|FloorDamages|PaletteColors)( +g_Party(?:Floor)?Damage\w*)",
            r"const \1\2",
            table,
        )
        if found != 3:
            raise ValueError(f"unexpected floor effect tables in {path}")
        out.files[path] = table
    out.files[f"{PARTY}/vitals.h"] = out.files[f"{character}/vitals.h"]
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
        text = remove_handlers(out.source(path), *signatures)
        out.files[path] = text + "\n" + bridge(f"{adapter}.inc")
        out.headers(Path(path).parent.as_posix(), "session_combat.h")


def encounters(out: Projection) -> None:
    area = "src/engine/area/encounter"
    check = f"{area}/area_encounter_check.c"
    zone = f"{area}/area_encounter_zone.c"
    header = out.source("src/engine/slus/slus.h")
    bound = re.search(r"#define MAP_ZONE_COUNT\s+([0-9]+)", header)
    table = out.source("src/engine/slus/actor_owner_run_data_2.c")
    offsets = re.findall(r"&g_AreaEncounterZones\[(\d+)\]", table)
    if not bound or not offsets or max(map(int, offsets)) >= int(bound[1]):
        raise ValueError("invalid encounter zone storage")
    text = remove_handlers(
        out.source(check),
        "static u8* Area_EncounterFindZone",
        "void Area_EncounterRollThreshold",
        "s32 Area_EncounterCanStart",
    )
    out.files[check] = "\n".join(
        (text, bound[0], bridge("encounter.inc", "formation.inc"))
    )
    out.files[zone] = replace_handler(out.source(zone), "u8* Area_EncounterFindZoneOf")
    out.headers(area, "session_encounter.h", "session_formation.h")


def events(out: Projection) -> None:
    """Keep the original boss registration, enemy task tables and field return."""
    entry = "src/engine/state/battle"
    encounter = f"{entry}/game_battle_start.c"
    hooks = bridge("whelp_battle.inc")
    placement = replace_handler(
        out.source(encounter), "static void Game_BattleSetEncounterSpot"
    )
    out.headers(entry, "session_battle.h", "session_formation.h")
    out.files[encounter] = (
        replace_handler(
            placement, "void Game_BattleStartEncounter", bridge("battle_party.inc")
        )
        + "\n"
        + bridge("scripted.inc")
    )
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
            out.source(path),
            event,
            hooks
            + f"\nMATCH {event}(u32 mode) {{ return session_whelp_event(mode, {pair}); }}",
        )
        out.files[path] = replace_handler(
            text, ending, f"MATCH {ending}(void) {{ session_whelp_finish({pair}); }}"
        )
        out.headers(Path(path).parent.as_posix(), "session_battle.h", "session_whelp.h")
    # Worker and Operator interrupt Breath with a message and a timed field return.
    train = "src/overlays/boss/boss007/16"
    script = f"{train}/boss007_16.c"
    text = replace_handler(out.source(script), "static void Boss_ChooseBattleEnding")
    out.files[script] = replace_handler(
        text,
        "static u8 Boss_RunBattleEvent",
        hooks + "\n" + bridge("capture.inc"),
    )
    out.headers(train, "session_battle.h", "session_whelp.h")


def entry(out: Projection) -> None:
    """Keep the five entry steps and their camera deltas beside Game_UpdateBattle."""
    gather_entry(out)
    gather(out)
    pattern = r"Step2 s_BattleScrollCellSteps\[CAMERA_DIR_COUNT\]\s*=\s*([^;]+);"
    steps = out.take_table(pattern, "battle camera step table")
    update = f"{MODE}/game_update.c"
    out.files[update] = (
        out.source(update)
        + f"\nstatic const Step2 entry_steps[CAMERA_DIR_COUNT] = {steps};\n"
        + bridge("battle_entry.inc")
    )
    out.headers(MODE, "session_combat.h")


def gather_entry(out: Projection) -> None:
    """Reserve the native image layout without exposing a second live cursor."""
    header = "include/game/state.h"
    text = out.source(header)
    field = "PartyGatherState gather;"
    offset = "ASSERT_PSX_OFFSET(GameState, gather,"
    if text.count(field) != 1 or text.count(offset) != 1:
        raise ValueError("unexpected gather state layout")
    out.files[header] = text.replace(
        field, "u8 gather_reserved[sizeof(PartyGatherState)];"
    ).replace(offset, "ASSERT_PSX_OFFSET(GameState, gather_reserved,")

    path = f"{MODE}/game_area_change.c"
    setup = """    g_PartyGatherActive      = 1;
    g_PartyGatherMode        = entry_mode;
    g_PartyGatherMemberIndex = 0;
    g_PartyGatherOriginX     = entry_index;
    g_PartyGatherOriginY     = entry_flags;
"""
    if out.files[path].count(setup) != 1:
        raise ValueError("unexpected area entry setup")
    out.files[path] = out.files[path].replace(setup, bridge("entry_begin.inc"))

    sample = "src/overlays/scenario/scena15/00"
    frame = f"{sample}/scene_frame.c"
    out.files[frame] = out.source(frame)
    for folder, source, zero in ((MODE, path, "0u"), (sample, frame, "0")):
        reset = f"g_Game.gather.active = {zero};"
        text = out.files[source]
        if text.count(reset) != 1:
            raise ValueError(f"unexpected gather reset in {source}")
        out.files[source] = '#include "session_formation.h"\n' + text.replace(
            reset, "session_gather_stop();"
        )
        out.headers(folder, "session_formation.h")
    out.headers(PARTY, "session_formation.h")


def gather(out: Projection) -> None:
    """Replace the mutable dispatch table and retain only immutable movement rows."""
    path = "src/engine/state/battle/game_battle_start.c"
    out.take_table(
        r"Callback g_GameGatherModeHandlers\[GAME_GATHER_MODE_COUNT\] = "
        r"\{Game_GatherStepFollow, Game_GatherStepByFacing,\s*Game_GatherStepMode4, Game_GatherDropMember\};",
        "gather modes",
    )
    states = out.take_table(
        r"SlotSource g_GameGatherMemberStates\[GAME_GATHER_MEMBER_STATE_COUNT\]\s*=\s*([^;]+);",
        "gather states",
    )
    text = remove_handlers(
        out.files[path],
        "void Game_GatherStepFollow",
        "void Game_GatherStepByFacing",
        "void Game_GatherStepMode4",
        "void Game_GatherDropMember",
        "static s32 Game_GatherAdvanceMember",
        "static s32 Game_GatherSelectMember",
    )
    text = re.sub(
        r"^static s32 +Game_Gather\w+\([^;]+;\n", "", text, flags=re.MULTILINE
    )
    out.files[path] = replace_handler(
        text,
        "void Game_GatherUpdate",
        f"static const SlotSource gather_states[] = {states};\n" + bridge("gather.inc"),
    )
