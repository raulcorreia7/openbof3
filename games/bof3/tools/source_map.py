"""Index selected metadata from the pinned Enhanced C source without a checkout."""

import argparse
import ast
import bisect
import io
import json
import operator
import re
import sqlite3
import subprocess
import tempfile
from collections import defaultdict
from contextlib import closing
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[3]
REVISION = (ROOT / "games/bof3/compat/revision.txt").read_text().strip()
OUTPUT = ROOT / "build/linux-sdl-gpu/reference/source-map.sqlite"
SCENE = "emi/scenario/scena00/00"
GAME = "emi/etc/game/00"
EXE = "exe/slus_004_22"
# Each row describes only the behavior supported by the referenced test.
PORTS = [
    (
        SCENE,
        "Scene_TestStepTrigger",
        "compat/include/bof3/compat/mine.hpp",
        "compat/mine_test.cpp",
        "Mine movement triggers, optional native comparison",
    ),
    (
        SCENE,
        "Scene_RunCageEscape",
        "src/scenario.cpp",
        "tests/dauna.py",
        "Cage input and timer progression",
    ),
    (
        GAME,
        "g_GameShopStock",
        "legacy/src/shop_catalog.cpp",
        "legacy/tests/retail_tables_parity_test.cpp",
        "Shop catalog import",
    ),
    (
        EXE,
        "g_AreaMapBundle",
        "legacy/src/field_catalog.cpp",
        "legacy/tests/areas_enumerating_parity_test.cpp",
        "Terrain import",
    ),
]


def record_ports(image, implementation, test, behaviors):
    for name, scope in behaviors.items():
        PORTS.append((image, name, implementation, test, scope))


WOODS = "emi/scenario/scena01/00"
BUNYAN = "emi/world00/area008/13"
SPELLS = "emi/battle/battle/15"
RPG_TEST = "tests/rpg_systems_parity_test.cpp"
DAMAGE_TEST = "tests/battle_minigames_campaign_parity_test.cpp"
FIELD_TEST = "legacy/tests/areas_enumerating_parity_test.cpp"

record_ports(
    WOODS,
    "compat/include/bof3/compat/woods.hpp",
    "compat/woods_test.cpp",
    {
        "Scene_StartPositionEvent": "All seven SCENA01 area position guards, optional native comparison",
        "Scene_CheckWoodsCell": "Cedar Woods cell interaction probe (g_SceneWoodsCellTriggers), optional native comparison",
        "Scene_BunyanPlateBegin": "Bunyan cabin door lockpick trigger (flags 3 & !4), optional native comparison",
    },
)
record_ports(
    WOODS,
    "src/party_catalog.cpp",
    "tests/dauna.py",
    {
        "Scene_InitOpeningParty": "Replace Whelp with Ryu in pajamas",
    },
)
record_ports(
    WOODS,
    "src/party_catalog.cpp",
    "tests/cedar_woods.py",
    {
        "Scene_SetPartyRyuTeepoRei": "Remove pajamas and form Ryu, Teepo and Rei at the Farm",
    },
)
record_ports(
    WOODS,
    "src/party_catalog.cpp",
    "tests/bunyan_raid.py",
    {
        "Scene_RemoveRei": "Remove Rei from active party for Mt. Glaus while retaining reserve stats",
    },
)
record_ports(
    WOODS,
    "src/party_catalog.cpp",
    "tests/mt_glaus_to_scena02.py",
    {
        "Party_JoinRei": "Rejoin Rei from reserve at Mt. Glaus cabin with preserved stats and gear",
    },
)
record_ports(
    WOODS,
    "src/scenario.cpp",
    "tests/dauna.py",
    {
        "Scene_RunWoodsArrival": "Arrival and transition into the house",
        "Scene_RunWakingCabin": "Dialogue barriers and release to the field",
    },
)
record_ports(
    WOODS,
    "src/scenario.cpp",
    "tests/cedar_woods.py",
    {
        "Scene_ShowHouseWarning": "House storage room warning while flag 28 is clear",
        "Scene_EnterCedarRegion": "McNeil Village arrival entry and Farm party transition",
        "Scene_RunMcneilArrival": "McNeil arrival, exit guard, Farm departure and flag 28",
        "Scene_DepartToFarm": "Teepo McNeil interaction into Farm transition",
    },
)
record_ports(
    WOODS,
    "src/scenario.cpp",
    "tests/bunyan_raid.py",
    {
        "Scene_RunYraallAmbush": "Yraall Road intro (flag 2) and Bunyan ambush (flag 3)",
        "Scene_BunyanPlateRun": "Bunyan cabin lockpick leader check, indoor entry, flag 4 and ITEM_PLATE",
        "Scene_ShowBunyanWarning": "Bunyan cabin exit warning while chest flag 4 / scene flag 6 is clear",
        "Scene_RunBunyanRaid": "Food raid (flag 6), outdoor confrontation, Rei departure (flag 5) and firewood trial (flag 7)",
    },
)
record_ports(
    WOODS,
    "src/scenario.cpp",
    "tests/mt_glaus_to_scena02.py",
    {
        "Scene_RooftopConfrontationRun": "Mt. Glaus sunset, cabin reunion/heal, Rei rejoin and scripted Nue ambush (flags 9/10)",
        "Scene_RunNueHunt": "Nue Cave blood trail, waterfall dive choice and scripted Nue Cave boss (flags 11-18)",
        "Scene_RunNueExit": "Nue Cave waterfall exit choice back through Mt. Glaus to Cedar Woods House",
        "Scene_RunCabinMorning": "Cedar Woods House post-Nue morning wake-up and party heal (flags 21/22)",
        "Scene_McneilRun": "McNeil Village post-Nue arrival and Loki/villager heist conversation (flags 58-60)",
        "Scene_RunManorDeparture": "Farm heist briefing, nightfall warp to McNeil Manor and chapter advance to SCENA02",
    },
)
record_ports(
    BUNYAN,
    "src/scenario.cpp",
    "tests/bunyan_raid.py",
    {
        "Area_TimerStart": "30-second firewood trial countdown initialization (900 ticks at 30 Hz)",
        "Area_TimerTick": "30 Hz firewood countdown and HUD progress updates",
        "Area_TimerEnd": "16-log threshold pass/retry evaluation at countdown end",
    },
)
record_ports(
    GAME,
    "compat/include/bof3/compat/cell.hpp",
    "compat/mine_test.cpp",
    {
        "Party_GetWalkType": "Split-layer 0x20/0x21 player walkability rule (func_801BB2B8)",
    },
)
record_ports(
    GAME,
    "legacy/src/field_actors.cpp",
    "tests/cedar_woods.py",
    {
        "Actor_SpawnPartyFromRecord": "AREA007 Rei and Teepo story party NPC placement and scripts",
    },
)
record_ports(
    GAME,
    "src/adventure.cpp",
    "tests/cedar_woods.py",
    {
        "Area_EncounterCanStart": "Suppress random encounters during pajama phase until flag 28",
    },
)
record_ports(
    GAME,
    "legacy/src/field_actors.cpp",
    FIELD_TEST,
    {
        "Area_RunSetupRecords": "Spawn stream record lengths and conditional branches",
        "g_SceneObjects": "Thirteen gene callbacks bound by slot and field guard",
    },
)
record_ports(
    EXE,
    "src/field.cpp",
    "tests/field_worldmap_parity_test.cpp",
    {
        "Game_IsLeaderEqual": "PL character ID, independent of portrait order and aliases",
    },
)
record_ports(
    EXE,
    "src/party_catalog.cpp",
    "tests/gene.py",
    {
        "Game_IsGeneFound": "Discovery guard reconstructed from learned genes",
    },
)
record_ports(
    GAME,
    "src/adventure.cpp",
    "tests/gene.py",
    {
        "Scene_RunGeneFound": "Trance grant and dialogue, nominal cue duration, diary reload",
    },
)
record_ports(
    EXE,
    "src/audio.cpp",
    "tests/gene.py",
    {
        "SND_XAStartStream": "Discovery cue 9",
    },
)
record_ports(
    GAME,
    "src/rpg_systems.cpp",
    RPG_TEST,
    {
        "Char_ApplyLevelUps": "Preserve current HP and AP when raising capacity",
    },
)
record_ports(
    SPELLS,
    "src/rpg_systems.cpp",
    RPG_TEST,
    {
        "Battle_PickFormation": "Fusion party and modifier predicates",
        "Battle_PickGeneFormRow": "Menu order and Fusion redirect",
        "Battle_RebuildFormAffinities": "Elemental cancellation",
        "Battle_BuildGeneActionList": "Ordered dragon abilities",
        "Battle_AppendComboIds": "Combo insertion",
    },
)
record_ports(
    "emi/battle/battle/03",
    "src/battle_engine.cpp",
    DAMAGE_TEST,
    {
        "Battle_RollBaseDamage": "Physical damage roll",
        "Battle_CalcPartyDefense": "Party defense term, verified against native decomp",
        "Battle_ScaleDamage": "Physical scaling",
        "Battle_FlagPreemptiveTurns": "EX turn eligibility (agility >= 2 * avg_opp && agility >= max_opp)",
        "Battle_SetPoisonDamage": "Poison turn-end HP loss rounding (hp + 5) / 10, verified against native decomp",
    },
)
record_ports(
    SPELLS,
    "src/battle_engine.cpp",
    DAMAGE_TEST,
    {
        "Battle_RollActionDamage": "Spell damage roll",
        "Battle_RollHPDamage": "HP-relative effect divisors",
        "Battle_RunEscapeCommand": "Scripted escape block, agility-diff escape table, and attempt-3 guarantee",
    },
)
record_ports(
    "emi/world00/area030/04",
    "src/activities.cpp",
    RPG_TEST,
    {
        "Fishing_LureConsume": "Remove one lure when the line breaks, with keep-lure override",
        "Fishing_CatchScore": "Length ratio in tenths",
        "Fishing_TotalScore": "16-bit score sum",
        "Fishing_DrawRank": "Rank thresholds",
    },
)
record_ports(
    "emi/etc/commu00/00",
    "src/activity_games.cpp",
    RPG_TEST,
    {
        "Fairy_UpdateFoodStock": "Food consumption per active fairy",
    },
)
record_ports(
    "emi/etc/shisu/00",
    "src/activity_games.cpp",
    RPG_TEST,
    {
        "Shisu_GetToppingSize": "Mackerel record to topping size",
    },
)
record_ports(
    "emi/etc/shisu/00",
    "src/minigames_presentation.cpp",
    RPG_TEST,
    {
        "Shisu_ScoreDish": "Seed, vinegar and kneading score terms",
    },
)

record_ports(
    "emi/etc/shop/00",
    "compat/include/bof3/compat/shop.hpp",
    "compat/shop_test.cpp",
    {
        "Shop_GetSellPrice": "Standard resale and antique item range",
        "Shop_ApplyPercent": "Integer purchase price at 70, 80 and 100 percent",
    },
)
record_ports(
    "emi/etc/shop/00",
    "src/activities.cpp",
    RPG_TEST,
    {
        "Shop_PickPricePercent": "Active party Coupons and Flier priority at shops 6 and 7",
    },
)

record_ports(
    EXE,
    "legacy/src/boot.cpp",
    "legacy/tests/media_overlays_parity_test.cpp",
    {
        "g_LogoExePath": "Read the ISO path from the boot executable text segment",
        "SYS_LoadExe": "Use the PS-X EXE load address and declared text size for file mapping",
        "SYS_StartLogo": "Follow the logo executable path and resolve its stream sector",
    },
)
record_ports(
    "exe/logo",
    "legacy/src/boot.cpp",
    "tests/client_playthrough.py",
    {
        "Logo_Main": "Start skips the opening, other face buttons leave it running",
        "Logo_DrawFrame": "Return to the title after displaying frame 220",
    },
)

record_ports(
    GAME,
    "compat/include/bof3/compat/cell.hpp",
    "compat/mine_test.cpp",
    {
        "Area_CellIsBlocked": "Static collision for all 256 map cell codes",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/height.hpp",
    "compat/height_test.cpp",
    {
        "Area_HeightSample": "Four-corner heightfield and per-cell height offset sampling on the half-cell lattice",
        "Area_HeightGet": "Directional edge and corner step rise calculation across all 8 facings",
        "Area_HeightRead": "Terrain height sampling with latched per-cell height offset",
        "Area_HeightReadStep": "Directional step height sampling with latched per-cell height offset",
    },
)
record_ports(
    GAME,
    "compat/include/bof3/compat/height.hpp",
    "compat/height_test.cpp",
    {
        "Area_IsStepTooHighAt": "Height step threshold (> 0x40 on step flag), verified against native decomp",
    },
)
record_ports(
    GAME,
    "src/field.cpp",
    "tests/field_traversal.py",
    {
        "Party_GetWalkType": "Split-layer walkability, directional 0xB0..0xB8 ladders, 0x70 one-way ledges, and height-step blocking on retail maps",
    },
)
record_ports(
    SPELLS,
    "compat/include/bof3/compat/dragon.hpp",
    "compat/dragon_test.cpp",
    {
        "Battle_CalcHeal": "Healing and undead holy-damage scaling table, verified against native decomp",
    },
)
record_ports(
    SPELLS,
    "src/battle.cpp",
    "tests/boss_dragon_parity.py",
    {
        "Battle_EnterDragonForm": "3-gene cap, dragon form transformation, skill list replacement, and 25-form sprite mapping",
        "Battle_TriggerEnemyEvents": "On-hit elemental, repeatable physical, poison, nothing-to-steal, and lethal enemy reactions",
        "Battle_RunEnemyEvents": "Turn-phase enemy HP/AP/low-HP/formation reaction transitions",
    },
)
record_ports(
    "emi/battle/battle/03",
    "src/battle.cpp",
    "tests/boss_dragon_parity.py",
    {
        "Battle_RebuildFormBattler": "Restore Form (0xD9) human template HP/skills/resistances restoration with AP and status carryover",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/progression.hpp",
    "compat/progression_test.cpp",
    {
        "Char_AddResistance": "Bounded resistance rank delta (cap 6, floor 0, zero sets 7 absorb), verified against native decomp",
        "Char_AddPercent": "Bounded 0..100 stat percentage delta, verified against native decomp",
        "Char_AbilityGetCost": "Spirit Ring (1/2 rounded up) and Shaman's Ring (3/4 rounded up) AP cost scaling, verified against native decomp",
    },
)
record_ports(
    "emi/etc/shop/00",
    "compat/include/bof3/compat/progression.hpp",
    "compat/progression_test.cpp",
    {
        "Char_GetExpForLevel": "Cumulative EXP threshold table lookup up to level 99, verified against native decomp",
    },
)
record_ports(
    GAME,
    "src/rpg_systems.cpp",
    "tests/progression_shops_camp.py",
    {
        "Char_ApplyLevelUps": "EXP curve level-ups with master modifiers, clamped gains, preserved spent HP/AP, and milestone lessons",
    },
)
record_ports(
    EXE,
    "src/activities.cpp",
    "tests/progression_shops_camp.py",
    {
        "Char_PreviewEquipStats": "Equipment PWR/DEF/AGL stat delta preview and eligibility enforcement",
    },
)
record_ports(
    "emi/etc/shop/00",
    "src/activities.cpp",
    "tests/progression_shops_camp.py",
    {
        "Menu_UpdateSkillInk": "Skill Ink recording and Skill Notes transfer/inoculation across party members",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/emi.hpp",
    "compat/emi_test.cpp",
    {
        "EMI_PartyFindArchive": "19-row party trio archive selector table (D_80181B34), verified against native decomp",
        "EMI_ArchiveLoadFamily": "EMI family table lookup and archive dispatch (plchar/plp/bpld/bplu), verified against native decomp",
        "EMI_PartyLoadCode": "Party personal-action code archive dispatch (plp), verified against native decomp",
        "EMI_PartyLoad": "Party field sprite archive dispatch (pl), verified against native decomp",
    },
)
record_ports(
    EXE,
    "legacy/src/streams.hpp",
    "legacy/tests/legacy_adapter_test.cpp",
    {
        "EMI_ReadToc": "EMI archive TOC parsing, 887-file disc inventory, 171 scan-only consumer mapping, and negative error handling",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/input.hpp",
    "compat/input_test.cpp",
    {
        "INPUT_GetRepeatedButtons": "Edge fire, 12-frame hold delay, 3-frame repeat cadence, chord overlap and release, verified against native decomp",
    },
)
record_ports(
    "emi/etc/start/08",
    "src/name_entry.cpp",
    "tests/boot_title_controls.py",
    {
        "Menu_NameEntryPick": "Directional repeat navigation, character editing, cancellation revert, commit and diary persistence",
    },
)
record_ports(
    "emi/etc/start/08",
    "src/menu.cpp",
    "tests/boot_title_controls.py",
    {
        "Menu_ConfigChooseHeader": "Settings edit, horizontal repeat adjustment, cancel revert and commit across title screens",
        "Menu_LoadGameScanCards": "Title Load Diary missing-save rejection and fresh-process diary resume",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/render.hpp",
    "compat/render_test.cpp",
    {
        "Area_PaletteCycle": "0x80 animated CLUT palette strip cycling, verified against native decomp",
        "Area_PaletteApplyTint": "12-plane 5-bit channel palette tint shifting and clamping, verified against native decomp",
    },
)
record_ports(
    EXE,
    "legacy/src/field_catalog.cpp",
    "tests/rendering_media_parity.py",
    {
        "Area_ApplyTileToQuad": "UV bank/quad/rect lookup, 0x80 animated palettes across 114 maps, and PS1 semi-transparency ABR/STP decoding",
    },
)
record_ports(
    "emi/world00/area030/04",
    "compat/include/bof3/compat/activities.hpp",
    "compat/activities_test.cpp",
    {
        "Fishing_CatchScore": "Length-to-limit tenths scaling, verified against native decomp",
        "Fishing_TotalScore": "32-species 16-bit total score sum, verified against native decomp",
    },
)
record_ports(
    "emi/etc/commu00/00",
    "compat/include/bof3/compat/activities.hpp",
    "compat/activities_test.cpp",
    {
        "Fairy_UpdateFoodStock": "5-battle interval hunter food yield minus 2 per fairy clamped 0..99, verified against native decomp",
    },
)
record_ports(
    "emi/etc/shisu/00",
    "compat/include/bof3/compat/activities.hpp",
    "compat/activities_test.cpp",
    {
        "Shisu_GetToppingSize": "Mackerel length thresholds 9..16, verified against native decomp",
        "Shisu_ScoreDish": "Four-ratio weighted Shisu score formula, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena02/00",
    "compat/include/bof3/compat/manor_wyndia.hpp",
    "compat/manor_wyndia_test.cpp",
    {
        "Scene_CheckManorStep": "All SCENA02 McNeil Manor, Courtyard, Roof and Bunyan step guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena02/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunManorApproach": "McNeil Manor approach entry, flags 0/4 and courtyard climb",
        "Scene_RunCourtyardGate": "Rocky courtyard gate scripted encounter and flag 7",
        "Scene_RunManorEntry": "Manor interior entry, Rei separation and AREA027 warp",
        "Scene_RunManorFight": "Manor Kassen scripted battle and flag 0x11",
        "Scene_RunGalleryFight": "Manor Galtel scripted battle and flags 0x12/0x13",
        "Scene_RunUpperFight": "Manor Doksen scripted battle, facing warps and flag 0x14",
        "Scene_RunMcneilHeist": "Roof Amalgam boss, McNeil/Cedar Woods House warps and flags 0x19/0x36/0x37",
        "Scene_RunCabinAttack": "Balio & Sunder capture battle with defeat continuation to Bunyan's Cabin",
        "Scene_RunBunyanRecovery": "Bunyan solo-Ryu recovery, heal and deferred chapter advance to SCENA03",
        "Scene_RemoveReiTeepo": "Remove Rei and Teepo from active party into reserve for solo Ryu arc",
    },
)
record_ports(
    "emi/scenario/scena03/00",
    "compat/include/bof3/compat/manor_wyndia.hpp",
    "compat/manor_wyndia_test.cpp",
    {
        "Scene_CheckWyndiaStep": "All six SCENA03 Wyndia/Basement/Genmel/Myrneg/Eygnock/Boumore step guards, verified against native decomp",
        "Scene_CheckWyndiaArrive": "Mt. Boumore 2nd arrive guard (Scene_MountBoumoreSecondBegin), verified against native decomp",
        "Scene_CheckWyndiaCell": "Mt. Boumore burst cell probe (g_SceneWyndiaCellTriggers), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena03/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunMyrnegAwakening": "Mt. Myrneg awakening, Flame gene discovery and chain to Wyndia Castle",
        "Scene_RunCastlePrison": "Wyndia Castle Basement prison, Balio/Sunder victory/defeat branches and heal",
        "Scene_RunGenmelArrival": "Eygnock Road separation, Genmel arrival and Nina rejoin (Party_JoinNinaYoung)",
        "Party_JoinNinaYoung": "Recruit or restore Nina into active party preserving progression",
        "Scene_RunBoumoreBurst": "Mt. Boumore burst cell event and flag 0x1d",
        "Scene_RunBoumoreWarp": "Mt. Boumore warp cutscene, Frost gene discovery and deferred chapter advance to SCENA04",
    },
)
record_ports(
    GAME,
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RequestChapterAdvance": "Deferred chapter increment on next field transition (skipping alternate intro 16->17)",
    },
)
record_ports(
    "emi/scenario/scena04/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckTowerStep": "Momo's Tower 1F facing/position step guards, verified against native decomp",
        "Scene_DispatchByPosition": "Momo's Tower Top rocket launch cell probe (g_ScenePositions), verified against native decomp",
        "Scene_BeginRocketLaunch": "Rocket launch trigger (scene 2 step 0), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena04/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunTowerVisit": "Momo's Tower party formation (Ryu/Nina/Momo) and tower visit recovery",
        "Scene_RunRocketLaunch": "Rocket launch through World Map -> Rocket Landing and chapter advance to SCENA05",
    },
)
record_ports(
    "emi/scenario/scena05/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckContestStep": "Plant, Dump, Maekyss Gorge, Cafe and Contest Outer step guards, verified against native decomp",
        "Scene_CheckContestCell": "Dump lever and gate cell probes (g_SceneDumpCellTriggers), verified against native decomp",
        "Scene_PullDumpLever": "Dump lever event flag 0x26 trigger, verified against native decomp",
        "Scene_OpenDumpGate": "Dump gate event flag 0x25 trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena05/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunDumpBattle": "Dump scripted battle trigger",
        "Scene_RunPecoBirth": "Peco recruitment (JoinPeco) and flag 8/9 completion",
        "Scene_RunGarrMatch": "Contest of Champions Garr match, Garr join and Wyndia World Map advance to SCENA06",
    },
)
record_ports(
    "emi/scenario/scena06/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckRhapalaStep": "Wyndia Castle, Rhapala, Maekyss Gorge, Lighthouse and Dock step guards, verified against native decomp",
        "Scene_CheckRhapalaCell": "Lighthouse Flame Chrysm, Generator and Beacon cell probes, verified against native decomp",
        "Scene_CheckFlameChrysm": "Lighthouse Flame Chrysm inventory check trigger, verified against native decomp",
        "Scene_TriggerGenerator": "Lighthouse generator trigger (flag 39), verified against native decomp",
        "Scene_TriggerBeacon": "Lighthouse beacon state selection (flags 0x27/0x2c + event flags 5/6), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena06/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunMaekyssGorge": "Maekyss Gorge scripted encounter (Bully/Stallion)",
        "Scene_RunLighthouseBoss": "Lighthouse Gazer boss encounter",
        "Scene_RunBeaconLight": "Lighthouse beacon activation (flag 0x2c) and Lighthouse Outside advance to SCENA07",
    },
)
record_ports(
    "emi/scenario/scena07/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/angel_adult_factory_test.cpp",
    {
        "Scene_CheckAngelStep": "Urkan Tapa, Angel Tower, Garr Fight, Tidal Caves and Dolphin step guards, verified against native decomp",
        "Scene_BeginGisshanFight": "Mt. Zublo Gisshan arrive trigger (AREA103), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena07/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunGisshanBattle": "Mt. Zublo Gisshan scripted battle and flag 3 completion",
        "Scene_RunAngelTower": "Angel Tower Garr duel (defeat-continues), companion removal and timeskip warp to SCENA08",
    },
)
record_ports(
    "emi/scenario/scena08/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/angel_adult_factory_test.cpp",
    {
        "Scene_CheckAdultStep": "Dauna Mine Adult and Mt. Levett step guards, verified against native decomp",
        "Scene_CheckAdultArrive": "Dauna Mine, Cedar Woods House, Manor, Ogre Road and Mikba Checkpoint arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena08/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunAdultAwakening": "Dauna Mine adult Ryu awakening scene",
        "Scene_RunMikbaFight": "Mikba Checkpoint boss fight, adult Ryu/Nina/Rei party load and advance to SCENA09",
    },
)
record_ports(
    "emi/scenario/scena09/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/angel_adult_factory_test.cpp",
    {
        "Scene_Scenario9TestStepTrigger": "Wyndia, Rhapala, Plant, Durandal, Hidden Factory and Angel Tower door step guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena09/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunFactoryBoss": "Hidden Factory Shroom boss encounter and flag 0x1e completion",
        "Scene_RunAngelTower": "Angel Tower Garr door opening (flag 0x20) and re-entry advance to SCENA10",
    },
)
record_ports(
    "emi/scenario/scena10/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario10TestStepTrigger": "Steel Beach, Angel Tower, Cliff Gaist and Machine Guild Dock step guards, verified against native decomp",
        "Scene_Scenario10TestArriveTrigger": "Junk Town, Tidal Caves, Cliff Gaist and Guild Dock arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena10/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunAnglerFight": "Steel Beach Angler scripted battle and flag 2 completion",
        "Scene_RunGaistDuel": "Cliff Gaist scripted duel and flags 0x3c/0x3d completion",
        "Scene_RunZigVoyage": "Zig boat voyage warp to Steel Beach Map (121) and advance to SCENA11",
    },
)
record_ports(
    "emi/scenario/scena11/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario11TestArriveTrigger": "Steel Beach Map facing-aware sea arrive guard, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena11/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunVoyageEnd": "Mariner Hut voyage completion warp to Steel Beach Map (121) and advance to SCENA12",
    },
)
record_ports(
    "emi/scenario/scena12/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario12TestStepTrigger": "Black Ship Ammonite, Boat, Boost Counter and Ship Deck step guards, verified against native decomp",
        "Scene_Scenario12TestArriveTrigger": "Steel Beach Map revisit arrive guard, verified against native decomp",
        "Scene_Scenario12TestCellTrigger": "Black Ship Boost Console and Ship Switch cell probes (g_SceneTriggerCells), verified against native decomp",
        "Scene_CheckBoostConsole": "Boost Console Momo-leader branch (scene 5 step 5 vs step 0), verified against native decomp",
        "Scene_ToggleShipSwitch": "Black Ship switch cell guard (flag 42 -> scene 7 step 0), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena12/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunAmmonite": "Black Ship Ammonite boss encounter, Kombinat Arrival (126) warp and advance to SCENA13",
    },
)
record_ports(
    "emi/scenario/scena13/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario13TestStepTrigger": "Freighter, Portal, Steel Grave, Dragnier Surface, Elder Fight, Colony and Kombinat step guards, verified against native decomp",
        "Scene_Scenario13TestArriveTrigger": "Dragnier Surface exit and Colony Outside arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena13/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunElderFight": "Dragnier Elder scripted battle and flag 0x1a completion",
        "Scene_RunDragnierExit": "Dragnier exit warp to Kombinat World Map (151), flag 0x1e and advance to SCENA14",
    },
)
record_ports(
    "emi/scenario/scena14/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario14TestStepTrigger": "Caer Xhan Lift and Desert Camp 0xA6 sand-pit step guards, verified against native decomp",
        "Scene_Scenario14TestArriveTrigger": "Ryu Dream First/Last, Caer Xhan Lift, Eden Teepo and Desert Camp arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena14/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunManmoFight": "Desert of Death Manmo scripted battle and flag 4 completion",
        "Scene_RunTeepoFight": "Ryu Dream Arwan + Dragon Lord bosses, flag 0x1f/0x31 and advance to SCENA15",
    },
)
record_ports(
    "emi/scenario/scena15/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario15TestStepTrigger": "Myria Station After Samples and Myria Room character-swap step guards, verified against native decomp",
        "Scene_Scenario15TestArriveTrigger": "Myria Room visions and party-reunion Teepo/Myria arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena15/00",
    "src/scenario.cpp",
    "legacy/tests/script_lowerer_parity_test.cpp",
    {
        "Scene_RunMyriaBattle": "Final Boss Myria scripted encounter, End Game Save warp and chapter advance skipping 16 -> SCENA17",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Game_IsScenarioAtMost": "Scenario upper-bound progress predicate, verified against native decomp",
        "Game_IsScriptVar0Equal": "Script variable slot 0 equality test, verified against native decomp",
        "Game_IsScriptVar1Equal": "Script variable slot 1 equality test, verified against native decomp",
        "Game_IsScriptVar2Equal": "Script variable slot 2 equality test, verified against native decomp",
        "Game_IsScriptVar3Equal": "Script variable slot 3 equality test, verified against native decomp",
        "Game_ScriptVarSet": "Masked 2-bit script variable selector write (0x0C >> 2), verified against native decomp",
        "Game_ScriptVarIsEqual": "Masked script variable equality test returning 1 or -1, verified against native decomp",
        "Game_ScriptVarInc": "Masked script variable increment, verified against native decomp",
        "Game_TestNever": "Constant-false script guard, verified against native decomp",
    },
)
record_ports(
    GAME,
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Scene_TestReturnPoint": "Non-Adult-Camp return-point trigger (cell 0xA1, y > 0x107fff, event 119), verified against native decomp",
        "Scene_StepToggleLock": "Toggle-lock timer countdown clearing event flag 28 on expiry, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena16/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Scene_TestStepNone": "SCENA16 Title Intro no-op step trigger, verified against native decomp",
        "Scene_TestArriveNone": "SCENA16 Title Intro no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena17/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Scene_Scenario17TestStepTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op step trigger, verified against native decomp",
        "Scene_Scenario17TestArriveTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena18/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Scene_Scenario18TestStepTrigger": "SCENA18 no-op step trigger, verified against native decomp",
        "Scene_Scenario18TestArriveTrigger": "SCENA18 no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena19/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/epilogue_state_test.cpp",
    {
        "Scene_Scenario19TestStepTrigger": "SCENA19 no-op step trigger, verified against native decomp",
        "Scene_Scenario19TestArriveTrigger": "SCENA19 no-op arrive trigger, verified against native decomp",
    },
)

SCHEMA = """
CREATE TABLE metadata(revision TEXT, parser TEXT);
CREATE TABLE images(image TEXT PRIMARY KEY, sha1 TEXT);
CREATE TABLE symbols(image TEXT, name TEXT, address INTEGER, type TEXT, size INTEGER,
                     PRIMARY KEY(image,name)) WITHOUT ROWID;
CREATE TABLE definitions(id INTEGER PRIMARY KEY, image TEXT, name TEXT, kind TEXT,
                         path TEXT, line INTEGER, address INTEGER, matched INTEGER);
CREATE TABLE edges(caller INTEGER, kind TEXT, name TEXT, target INTEGER, line INTEGER, slot INTEGER);
CREATE TABLE constants(owner INTEGER, slot INTEGER, value INTEGER, line INTEGER);
CREATE TABLE ids(name TEXT, value INTEGER, path TEXT, line INTEGER);
CREATE TABLE ports(image TEXT, name TEXT, implementation TEXT, test TEXT, scope TEXT);
CREATE VIEW links AS
 SELECT a.image, a.name AS caller, e.kind, e.slot, e.name AS target,
        b.image AS target_image, a.path, e.line, b.address AS target_address
 FROM edges e JOIN definitions a ON a.id=e.caller LEFT JOIN definitions b ON b.id=e.target;
"""
RULES = """
id: function
language: C
rule: {kind: function_definition}
---
id: global
language: C
rule:
  kind: init_declarator
  not:
    inside: {kind: function_definition, stopBy: end}
---
id: lookup
language: C
rule: {kind: subscript_expression}
---
id: enum
language: C
rule: {kind: enumerator_list}
---
id: call
language: C
rule: {kind: call_expression}
"""


def snapshot(repo):
    git = ["git", "--no-replace-objects", "--no-lazy-fetch", "-C", str(repo)]
    paths = subprocess.check_output(
        [*git, "ls-tree", "-r", "--name-only", REVISION, "config", "include", "src"],
        text=True,
    ).splitlines()
    paths = [
        p
        for p in paths
        if p.endswith((".h", ".c", "/splat.yaml"))
        or p.startswith("config/symbols/")
        and p.endswith(".toml")
    ]
    requests = "".join(f"{REVISION}:{p}\n" for p in paths).encode()
    data = io.BytesIO(
        subprocess.check_output([*git, "cat-file", "--batch"], input=requests)
    )
    files = {}
    for path in paths:
        _, kind, size = data.readline().split()
        if kind != b"blob":
            raise ValueError(path)
        files[path] = data.read(int(size)).decode("utf-8", errors="replace")
        if data.read(1) != b"\n":
            raise ValueError(path)
    return files


def catalog(db, files):
    owners = {}
    addresses = {}
    imports = {}
    for path, text in files.items():
        if path.endswith("/splat.yaml"):
            image = path[7 : -len("/splat.yaml")]
            digest = re.search(r"(?m)^sha1:\s*([0-9a-f]{40})", text)
            db.execute(
                "INSERT INTO images VALUES (?,?)",
                (image, digest[1] if digest else None),
            )
            imports[image] = re.findall(r"(?m)^\s*- ((?:exe|emi)/[\w/]+)\s*$", text)
            if image.startswith("emi/"):
                owners["/".join(image.split("/")[-2:])] = image
            for source in re.findall(
                r"(?m)^\s*- \[\w+,\s*[\w.]+,\s*(engine/[\w/]+)", text
            ):
                owners[f"src/{source}.c"] = image
        if path.startswith("config/symbols/"):
            for image, entries in tomllib.loads(text).items():
                for name, row in entries.items():
                    addresses[image, name] = row["addr"]
                    db.execute(
                        "INSERT INTO symbols VALUES (?,?,?,?,?)",
                        (image, name, row["addr"], row.get("type"), row.get("size")),
                    )
    return owners, addresses, imports


def owner(path, owners):
    if path.startswith("src/logo/"):
        return "exe/logo"
    if path.startswith("src/engine/slus/"):
        return EXE
    if path.startswith("src/engine/game/00/"):
        return GAME
    return owners.get(path) or owners.get("/".join(path.split("/")[-3:-1]))


def placements(files, owners):
    result = defaultdict(set)
    for path, text in files.items():
        image = owner(path, owners)
        if not image or not path.endswith(".c") or path.endswith(".inc.c"):
            continue
        result[path].add(image)
        for ref in re.findall(r'(?m)^#include\s+"([^"]+\.inc\.c)"', text):
            result["src/" + ref].add(image)
    return result


def syntax(files):
    # Batch whole files in memory. Attribute each node by its first line and
    # reject parser recovery ranges extending into another translation unit.
    starts, paths, parts = [], [], []
    line = 0
    for path, text in files.items():
        if not path.endswith((".c", ".h")):
            continue
        starts.append(line)
        paths.append(path)
        # The C parser treats a postfix ALIGNED annotation as a function
        # declarator. Blank only that attribute and retain all source offsets.
        text = re.sub(
            r"(?<=\])[ \t]*ALIGNED\([0-9]+\)(?=[ \t]*=)",
            lambda match: " " * len(match[0]),
            text,
        )
        parts.append(text + "\n\n")
        line += text.count("\n") + 2
        if line >= 5500:
            yield from scan(starts, paths, parts)
            starts, paths, parts = [], [], []
            line = 0
    if paths:
        yield from scan(starts, paths, parts)


def scan(starts, paths, parts):
    output = subprocess.check_output(
        ["ast-grep", "scan", "--stdin", "--inline-rules", RULES, "--json=stream"],
        input="".join(parts).encode(),
    )
    for item in sorted(
        map(json.loads, output.splitlines()),
        key=lambda row: row["range"]["byteOffset"]["start"],
    ):
        begin = item["range"]["start"]["line"]
        end = item["range"]["end"]["line"]
        i = bisect.bisect_right(starts, begin) - 1
        if i + 1 == len(starts) or end < starts[i + 1]:
            yield (
                paths[i],
                begin - starts[i] + 1,
                end - starts[i] + 1,
                item["ruleId"],
                item["text"],
                item["range"]["start"]["column"],
                item["range"]["end"]["column"],
            )


def entries(text):
    """Split top-level initializer fields, preserving zero-based slot and line."""
    depth = start = line = slot = 0
    text = re.sub(
        r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
        lambda m: " " + "\n" * m[0].count("\n"),
        text,
        flags=re.DOTALL,
    )
    for token in re.finditer(r"[][(){},]", text + ","):
        if token[0] != ",":
            depth += 1 if token[0] in "[({" else -1
        elif depth == 0:
            field = text[start : token.start()]
            value = field.strip()
            if value:
                yield (
                    slot,
                    line + field[: len(field) - len(field.lstrip())].count("\n"),
                    value,
                )
            start = token.end()
            line += field.count("\n")
            slot += 1


OPS = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.BitOr: operator.or_,
    ast.BitAnd: operator.and_,
    ast.LShift: operator.lshift,
}


def enum_value(expr, known):
    # Never execute source expressions. Keep unsupported C arithmetic unknown.
    def read(node):
        if isinstance(node, ast.Constant) and type(node.value) is int:
            return node.value
        if isinstance(node, ast.Name):
            return known[node.id]
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
            return -read(node.operand)
        if isinstance(node, ast.BinOp):
            right = read(node.right)
            if isinstance(node.op, ast.LShift) and not 0 <= right <= 31:
                raise ValueError
            return OPS[type(node.op)](read(node.left), right)
        raise ValueError

    expr = re.sub(r"\b(0x[\da-f]+|\d+)[ul]+\b", r"\1", expr, flags=re.IGNORECASE)
    try:
        value = read(ast.parse(expr, mode="eval").body)
        if -(2**31) <= value < 2**32:
            return value
    except (ValueError, KeyError, SyntaxError):
        return None


def enums(db, path, line, text):
    known = {}
    value = 0
    for _, offset, field in entries(text[1:-1]):
        name, sep, expr = field.partition("=")
        name = name.strip()
        if not name.isidentifier():
            value = None
            continue
        if sep:
            value = enum_value(expr.strip(), known)
        db.execute(
            "INSERT INTO ids VALUES (?,?,?,?)", (name, value, path, line + offset)
        )
        if value is not None:
            known[name] = value
            value += 1


def definition(kind, text):
    if kind == "function":
        match = re.search(r"(\w+)\s*\(", text.partition("{")[0])
    else:
        match = re.match(r"\**\s*(\w+)\s*(?:\[[^\]]*\]\s*)*=", text)
    return match[1] if match else None


def index(db, files):
    db.executescript(SCHEMA)
    parser = subprocess.check_output(["ast-grep", "--version"], text=True).strip()
    db.execute("INSERT INTO metadata VALUES (?,?)", (REVISION, parser))
    owners, symbols, imports = catalog(db, files)
    symbol_owners = defaultdict(list)
    for image, name in symbols:
        symbol_owners[name].append(image)
    definitions = defaultdict(list)
    calls = defaultdict(list)
    names = defaultdict(list)
    images = placements(files, owners)
    parsed = set()

    def nodes():
        for row in syntax(files):
            if row[3] == "function":
                parsed.add(row[:2])
            yield row
        # A conditional with alternative opening braces can confuse Tree-sitter.
        # Recover only a top-level MATCH signature and its unindented terminator.
        for path, source in files.items():
            if not path.endswith(".c"):
                continue
            for decl in re.finditer(r"(?m)^MATCH\s+[^\n;{]+\([^\n;]*\)\s*\{", source):
                line = source.count("\n", 0, decl.start()) + 1
                if (path, line) in parsed:
                    continue
                stop = source.find("\n}", decl.end())
                if stop != -1:
                    text = source[decl.start() : stop + 2]
                    yield path, line, line + text.count("\n"), "function", text, 0, 1

    for path, line, end, kind, text, col, last in nodes():
        if kind == "enum":
            enums(db, path, line, text)
        elif kind in ("call", "lookup"):
            calls[path].append((line, col, kind, text))
        elif name := definition(kind, text):
            known = symbol_owners.get(name, [])
            images_here = sorted(images[path]) or (known if len(known) == 1 else [None])
            for image in images_here:
                address = symbols.get((image, name))
                if address is None:
                    lines = files[path].splitlines()
                    hint = (
                        re.search(
                            r"(?:func|D)_([\dA-Fa-f]{8})\s*\*/\s*$", lines[line - 2]
                        )
                        if line > 1
                        else None
                    )
                    if hint:
                        address = int(hint[1], 16)
                    elif re.fullmatch(r"(?:func|D)_[\dA-Fa-f]{8}", name):
                        address = int(name.split("_")[1], 16)
                matched = int(
                    kind == "function"
                    and bool(re.search(r"\bMATCH\b", text.partition("{")[0]))
                )
                key = db.execute(
                    "INSERT INTO definitions VALUES(NULL,?,?,?,?,?,?,?)",
                    (image, name, kind, path, line, address, matched),
                ).lastrowid
                names[name].append((image, path, key))
                definitions[path].append((line, end, key, image, kind, text, col, last))
    link(db, definitions, calls, names, symbols, imports)
    # This X-macro binds resident and area functions in one table. Store
    # virtual addresses. Resolving by address alone would mix overlays.
    scene_objects = names.get("g_SceneObjects", [])
    for image, path, key in scene_objects:
        if image != GAME:
            continue
        block = files[path].split("#define SCENE_HANDLERS(SCENE_HANDLER)", 1)[1]
        block = block.split("DECLARE_SCENE_HANDLERS", 1)[0]
        callbacks = list(re.finditer(r"SCENE_HANDLER\(func_([0-9A-Fa-f]{8})\)", block))
        if len(callbacks) != 66:
            raise ValueError("Unexpected g_SceneObjects shape")
        start = (
            files[path].count("\n", 0, files[path].index("#define SCENE_HANDLERS(")) + 1
        )
        for slot, match in enumerate(callbacks):
            db.execute(
                "INSERT INTO constants VALUES(?,?,?,?)",
                (
                    key,
                    slot,
                    int(match[1], 16),
                    start + block.count("\n", 0, match.start()),
                ),
            )

    db.executescript("""
    CREATE INDEX by_owner ON constants(owner,slot);
    CREATE INDEX by_name ON definitions(name);
    CREATE INDEX by_address ON definitions(address);
    CREATE INDEX by_target ON edges(target);
    CREATE INDEX by_caller ON edges(caller);
    CREATE INDEX by_enum ON ids(name);
    CREATE INDEX by_slot ON edges(name);
    CREATE INDEX by_symbol ON symbols(name);
    """)


def link(db, definitions, calls, names, symbols, imports):
    for path, rows in definitions.items():
        sites = sorted(calls[path])
        for line, end, key, image, kind, text, col, last in rows:

            def add(name, role, where, slot=None, *, path=path, image=image, key=key):
                candidates = names.get(name, [])
                if not candidates:
                    return
                same_file = [r for r in candidates if r[1] == path and r[0] == image]
                same_image = [r for r in candidates if image and r[0] == image]
                resident = [r for r in candidates if r[0] in (GAME, EXE)]
                address = symbols.get((image, name))
                aliases = [
                    r
                    for r in candidates
                    if address and symbols.get((r[0], name)) == address
                ]
                explicit = [r for r in candidates if r[0] in imports.get(image, [])]
                found = same_file or same_image or aliases or resident or explicit
                target = found[0][2] if len(found) == 1 else None
                db.execute(
                    "INSERT INTO edges VALUES(?,?,?,?,?,?)",
                    (key, role, name, target, where, slot),
                )

            if kind == "global":
                value = text.partition("=")[2].strip()
                if not value.startswith("{"):
                    continue
                for slot, offset, field in entries(value[1:-1]):
                    if field.startswith("["):
                        break
                    # Scene actor and trigger arrays cast through a void
                    # callback before converting to the table's signed type.
                    ref = re.fullmatch(
                        r"(?:\(\w+\*?\)\s*|\(\w+\s*\(\*\)\(void\)\)\s*)*&?(\w+)", field
                    )
                    if ref and ref[1] in names:
                        add(ref[1], "slot", line + offset, slot)
                    elif re.fullmatch(
                        r"-?(?:0[xX][0-9a-fA-F]+|0|[1-9]\d*)[uUlL]*", field
                    ):
                        number = int(field.rstrip("uUlL"), 0)
                        if -(2**31) <= number < 2**32:
                            db.execute(
                                "INSERT INTO constants VALUES(?,?,?,?)",
                                (key, slot, number, line + offset),
                            )
                continue
            start = bisect.bisect_left(sites, (line, col))
            for i in range(start, len(sites)):
                where, column, role, expr = sites[i]
                if (where, column) >= (end, last):
                    break
                direct = re.match(r"(\w+)\s*\(", expr)
                indexed = re.match(r"(\w+)\s*\[", expr)
                dispatch = re.match(r"SYS_DISPATCH\w*\s*\(\s*(\w+)", expr)
                if role == "lookup":
                    if indexed:
                        add(indexed[1], "lookup", where)
                elif dispatch or indexed:
                    add((dispatch or indexed)[1], "dispatch", where)
                elif direct:
                    add(direct[1], "call", where)


def build(repo, output):
    files = snapshot(repo)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        path = Path(temp) / "map.sqlite"
        with closing(sqlite3.connect(path)) as db:
            index(db, files)
            for image, name, impl, test, scope in PORTS:
                if not db.execute(
                    "SELECT 1 FROM symbols WHERE image=? AND name=?", (image, name)
                ).fetchone():
                    raise ValueError(name)
                for file in (impl, test):
                    if not (ROOT / "games/bof3" / file).is_file():
                        raise FileNotFoundError(file)
                db.execute(
                    "INSERT INTO ports VALUES(?,?,?,?,?)",
                    (image, name, impl, test, scope),
                )
            db.commit()
            for table in (
                "images",
                "symbols",
                "definitions",
                "edges",
                "constants",
                "ids",
                "ports",
            ):
                print(table, db.execute(f"SELECT count(*) FROM {table}").fetchone()[0])
        path.replace(output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("decomp", type=Path)
    args = cli.parse_args()
    build(args.decomp, OUTPUT)
