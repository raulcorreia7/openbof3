"""Curated parity-port records included in the source-map database."""

from .model import EXE, GAME, SCENE

PORTS = [
    (
        SCENE,
        "Scene_TestStepTrigger",
        "include/bof3/mine_triggers.hpp",
        "tests/field_triggers_test.cpp",
        "Mine movement triggers",
    ),
    (
        GAME,
        "g_GameShopStock",
        "importer/src/shop_catalog.cpp",
        "importer/tests/retail_tables_parity_test.cpp",
        "Shop catalog import",
    ),
    (
        EXE,
        "g_AreaMapBundle",
        "importer/src/field_catalog.cpp",
        "importer/tests/areas_enumerating_parity_test.cpp",
        "Terrain import",
    ),
]


def record_ports(image, implementation, test, behaviors):
    for name, scope in behaviors.items():
        PORTS.append((image, name, implementation, test, scope))


WOODS = "emi/scenario/scena01/00"
SPELLS = "emi/battle/battle/15"
FIELD_TEST = "importer/tests/areas_enumerating_parity_test.cpp"

record_ports(
    "emi/etc/game/01",
    "src/title/title_screen.cpp",
    "tests/menus_world_save_test.cpp",
    {
        "Title_UpdateStartButton": "Start gate and same-dispatch skip or selection",
        "Title_WaitFade": "Mural completion and initial banner timer",
        "Title_AdvanceFade": "Banner countdown and prompt transition",
        "Title_StartFade": "Prompt countdown and attract fade",
        "Title_StartSelectedGame": "Wait for the window before launching attract mode",
        "Title_WaitInput": "Interrupt or finish attract mode",
        "Title_UpdateChoicePrompt": "Wait for main thread and clear selection",
        "Title_Leave": "Wait for the window before handing off to the menu",
    },
)
record_ports(
    "emi/etc/start/08",
    "include/bof3/title_choice.hpp",
    "tests/menus_world_save_test.cpp",
    {
        "Menu_CampChoiceScanCards": "Selection and notice after both card reads",
        "Menu_CampChoiceSetupSlide": "Initialize choice slide",
        "Menu_CampChoiceSlideIn": "Slide progress and row brightness",
        "Menu_CampChoicePick": "Input gate, cursor, selection and confirmation",
        "Menu_CampChoiceEnd": "New Game or Continue when the fade ends",
    },
)
record_ports(
    "emi/etc/start/08",
    "src/menu/name_entry.cpp",
    "tests/menus_world_save_test.cpp",
    {
        "Menu_NameEntryPick": "Grid navigation, draft edits, sounds and name confirmation",
    },
)
record_ports(
    WOODS,
    "include/bof3/woods_triggers.hpp",
    "tests/field_triggers_test.cpp",
    {
        "Scene_StartPositionEvent": "All seven SCENA01 area position guards",
        "Scene_CheckWoodsCell": "Cedar Woods cell interaction probe",
        "Scene_BunyanPlateBegin": "Bunyan cabin door lockpick trigger (flags 3 & !4)",
    },
)
record_ports(
    GAME,
    "include/bof3/walk_cells.hpp",
    "tests/area_collision_test.cpp",
    {
        "Party_GetWalkType": "Split-layer 0x20/0x21 player walkability rule",
    },
)
record_ports(
    GAME,
    "importer/src/field_actors.cpp",
    FIELD_TEST,
    {
        "Area_RunSetupRecords": "Spawn stream record lengths and conditional branches",
        "g_SceneObjects": "Thirteen gene callbacks bound by slot and field guard",
    },
)

record_ports(
    "emi/etc/shop/00",
    "include/bof3/shop_prices.hpp",
    "tests/menus_world_save_test.cpp",
    {
        "Shop_GetSellPrice": "Standard resale and antique item range",
        "Shop_ApplyPercent": "Integer purchase price at 70, 80 and 100 percent",
    },
)

record_ports(
    EXE,
    "importer/src/boot.cpp",
    "importer/tests/media_overlays_parity_test.cpp",
    {
        "g_LogoExePath": "Read the ISO path from the boot executable text segment",
        "SYS_LoadExe": "Use the PS-X EXE load address and declared text size for file mapping",
        "SYS_StartLogo": "Follow the logo executable path and resolve its stream sector",
    },
)

record_ports(
    GAME,
    "include/bof3/walk_cells.hpp",
    "tests/area_collision_test.cpp",
    {
        "Area_CellIsBlocked": "Static collision for all 256 map cell codes",
    },
)
record_ports(
    EXE,
    "include/bof3/terrain.hpp",
    "tests/area_collision_test.cpp",
    {
        "Area_HeightSample": "Four-corner heightfield and per-cell height offset sampling on the half-cell lattice",
        "Area_HeightGet": "Directional edge and corner step rise calculation across all 8 facings",
        "Area_HeightRead": "Terrain height sampling with latched per-cell height offset",
        "Area_HeightReadStep": "Directional step height sampling with latched per-cell height offset",
    },
)
record_ports(
    GAME,
    "include/bof3/terrain.hpp",
    "tests/area_collision_test.cpp",
    {
        "Area_IsStepTooHighAt": "Height step threshold (> 0x40 on step flag)",
    },
)
record_ports(
    SPELLS,
    "src/dragon/dragon_system.cpp",
    "tests/battle_and_dragon_test.cpp",
    {
        "Battle_CalcHeal": "Healing and undead holy-damage scaling table",
    },
)
record_ports(
    EXE,
    "include/bof3/progression.hpp",
    "tests/progression_test.cpp",
    {
        "Char_AddResistance": "Bounded resistance rank delta (cap 6, floor 0, zero sets 7 absorb)",
        "Char_AddPercent": "Bounded 0..100 stat percentage delta",
        "Char_AbilityGetCost": "Spirit Ring (1/2 rounded up) and Shaman's Ring (3/4 rounded up) AP cost scaling",
    },
)
record_ports(
    "emi/etc/shop/00",
    "include/bof3/progression.hpp",
    "tests/progression_test.cpp",
    {
        "Char_GetExpForLevel": "Cumulative EXP threshold table lookup up to level 99",
    },
)
record_ports(
    EXE,
    "importer/src/party_catalog.cpp",
    "importer/tests/retail_tables_parity_test.cpp",
    {
        "EMI_PartyFindArchive": "19-row party trio archive selector table",
        "EMI_ArchiveLoadFamily": "EMI family table lookup and archive dispatch (plchar/plp/bpld/bplu)",
        "EMI_PartyLoadCode": "Party personal-action code archive dispatch (plp)",
        "EMI_PartyLoad": "Party field sprite archive dispatch (pl)",
    },
)
record_ports(
    EXE,
    "importer/src/streams.hpp",
    "importer/tests/retail_adapter_test.cpp",
    {
        "EMI_ReadToc": "EMI archive TOC parsing, 887-file disc inventory, scan-only consumer mapping, and negative error handling",
    },
)
record_ports(
    EXE,
    "include/bof3/frame_dispatch.hpp",
    "tests/frame_dispatch_test.cpp",
    {
        "INPUT_GetRepeatedButtons": "Edge fire, 12-frame hold delay, 3-frame repeat cadence, chord overlap and release",
    },
)
record_ports(
    EXE,
    "src/area/area_presenter.cpp",
    "tests/field_and_act1_test.cpp",
    {
        "Area_PaletteCycle": "0x80 animated CLUT palette strip cycling",
        "Area_PaletteApplyTint": "12-plane 5-bit channel palette tint shifting and clamping",
    },
)
record_ports(
    "emi/world00/area030/04",
    "src/fishing/fishing_game.cpp",
    "tests/minigames_audio_ui_test.cpp",
    {
        "Fishing_CatchScore": "Length-to-limit tenths scaling",
        "Fishing_TotalScore": "32-species 16-bit total score sum",
    },
)
record_ports(
    "emi/etc/commu00/00",
    "src/fairy_village/fairy_village.cpp",
    "tests/minigames_audio_ui_test.cpp",
    {
        "Fairy_UpdateFoodStock": "5-battle interval hunter food yield minus 2 per fairy clamped 0..99",
    },
)
record_ports(
    "emi/etc/shisu/00",
    "include/bof3/domain/scenario/parch_shisu.hpp",
    "tests/domain/domain_scenario_act2_test.cpp",
    {
        "Shisu_GetToppingSize": "Mackerel length thresholds 9..16",
        "Shisu_ScoreDish": "Four-ratio weighted Shisu score formula",
    },
)
record_ports(
    "emi/scenario/scena02/00",
    "src/field/triggers_scena02_manor.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckManorStep": "All SCENA02 McNeil Manor, Courtyard, Roof and Bunyan step guards",
    },
)
record_ports(
    "emi/scenario/scena03/00",
    "src/field/triggers_scena03_wyndia.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckWyndiaStep": "All six SCENA03 Wyndia/Basement/Genmel/Myrneg/Eygnock/Boumore step guards",
        "Scene_CheckWyndiaArrive": "Mt. Boumore 2nd arrive guard",
        "Scene_CheckWyndiaCell": "Mt. Boumore burst cell probe",
    },
)
record_ports(
    "emi/scenario/scena04/00",
    "src/field/triggers_scena04_tower.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckTowerStep": "Momo's Tower 1F facing/position step guards",
        "Scene_DispatchByPosition": "Momo's Tower Top rocket launch cell probe",
        "Scene_BeginRocketLaunch": "Rocket launch trigger (scene 2 step 0)",
    },
)
record_ports(
    "emi/scenario/scena05/00",
    "src/field/triggers_scena05_contest.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckContestStep": "Plant, Dump, Maekyss Gorge, Cafe and Contest Outer step guards",
        "Scene_CheckContestCell": "Dump lever and gate cell probes",
        "Scene_PullDumpLever": "Dump lever event flag 0x26 trigger",
        "Scene_OpenDumpGate": "Dump gate event flag 0x25 trigger",
    },
)
record_ports(
    "emi/scenario/scena06/00",
    "src/field/triggers_scena06_rhapala.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckRhapalaStep": "Wyndia Castle, Rhapala, Maekyss Gorge, Lighthouse and Dock step guards",
        "Scene_CheckRhapalaCell": "Lighthouse Flame Chrysm, Generator and Beacon cell probes",
        "Scene_CheckFlameChrysm": "Lighthouse Flame Chrysm inventory check trigger",
        "Scene_TriggerGenerator": "Lighthouse generator trigger (flag 39)",
        "Scene_TriggerBeacon": "Lighthouse beacon state selection (flags 0x27/0x2c + event flags 5/6)",
    },
)
record_ports(
    "emi/scenario/scena07/00",
    "src/field/triggers_scena07_angel_tower.hpp",
    "tests/story_childhood_test.cpp",
    {
        "Scene_CheckAngelStep": "Urkan Tapa, Angel Tower, Garr Fight, Tidal Caves and Dolphin step guards",
        "Scene_BeginGisshanFight": "Mt. Zublo Gisshan arrive trigger (AREA103)",
    },
)
record_ports(
    "emi/scenario/scena08/00",
    "src/field/triggers/scena08_adult_timeskip.hpp",
    "tests/story_early_adult_test.cpp",
    {
        "Scene_CheckAdultStep": "Dauna Mine Adult and Mt. Levett step guards",
        "Scene_CheckAdultArrive": "Dauna Mine, Cedar Woods House, Manor, Ogre Road and Mikba Checkpoint arrive guards",
    },
)
record_ports(
    "emi/scenario/scena09/00",
    "src/field/triggers/scena09_hidden_factory.hpp",
    "tests/story_early_adult_test.cpp",
    {
        "Scene_Scenario9TestStepTrigger": "Wyndia, Rhapala, Plant, Durandal, Hidden Factory and Angel Tower door step guards",
    },
)
record_ports(
    "emi/scenario/scena10/00",
    "src/field/triggers/scena10_sea_and_guild.hpp",
    "tests/story_early_adult_test.cpp",
    {
        "Scene_Scenario10TestStepTrigger": "Steel Beach, Angel Tower, Cliff Gaist and Machine Guild Dock step guards",
        "Scene_Scenario10TestArriveTrigger": "Junk Town, Tidal Caves, Cliff Gaist and Guild Dock arrive guards",
    },
)
record_ports(
    "emi/scenario/scena11/00",
    "src/field/triggers/scena11_mariner_voyage.hpp",
    "tests/story_early_adult_test.cpp",
    {
        "Scene_Scenario11TestArriveTrigger": "Steel Beach Map facing-aware sea arrive guard",
    },
)
record_ports(
    "emi/scenario/scena12/00",
    "src/field/triggers/scena12_black_ship.hpp",
    "tests/story_early_adult_test.cpp",
    {
        "Scene_Scenario12TestStepTrigger": "Black Ship Ammonite, Boat, Boost Counter and Ship Deck step guards",
        "Scene_Scenario12TestArriveTrigger": "Steel Beach Map revisit arrive guard",
        "Scene_Scenario12TestCellTrigger": "Black Ship Boost Console and Ship Switch cell probes",
        "Scene_CheckBoostConsole": "Boost Console Momo-leader branch (scene 5 step 5 vs step 0)",
        "Scene_ToggleShipSwitch": "Black Ship switch cell guard (flag 42 -> scene 7 step 0)",
    },
)
record_ports(
    "emi/scenario/scena13/00",
    "src/field/triggers/scena13_dragnier_elder.hpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario13TestStepTrigger": "Freighter, Portal, Steel Grave, Dragnier Surface, Elder Fight, Colony and Kombinat step guards",
        "Scene_Scenario13TestArriveTrigger": "Dragnier Surface exit and Colony Outside arrive guards",
    },
)
record_ports(
    "emi/scenario/scena14/00",
    "src/field/triggers/scena14_desert_caer_xhan.hpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario14TestStepTrigger": "Caer Xhan Lift and Desert Camp 0xA6 sand-pit step guards",
        "Scene_Scenario14TestArriveTrigger": "Ryu Dream First/Last, Caer Xhan Lift, Eden Teepo and Desert Camp arrive guards",
    },
)
record_ports(
    "emi/scenario/scena15/00",
    "src/field/triggers/scena15_myria_station.hpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario15TestStepTrigger": "Myria Station After Samples and Myria Room character-swap step guards",
        "Scene_Scenario15TestArriveTrigger": "Myria Room visions and party-reunion Teepo/Myria arrive guards",
    },
)
record_ports(
    EXE,
    "include/bof3/scenario_conditions.hpp",
    "tests/scenario_conditions_test.cpp",
    {
        "Game_IsScenarioAtMost": "Scenario upper-bound progress predicate",
        "Game_IsScriptVar0Equal": "Script variable slot 0 equality test",
        "Game_IsScriptVar1Equal": "Script variable slot 1 equality test",
        "Game_IsScriptVar2Equal": "Script variable slot 2 equality test",
        "Game_IsScriptVar3Equal": "Script variable slot 3 equality test",
        "Game_TestNever": "Constant-false script guard",
    },
)
record_ports(
    EXE,
    "include/bof3/scenario_variables.hpp",
    "tests/scenario_variables_test.cpp",
    {
        "Game_ScriptVarSet": "Masked 2-bit script variable selector write (0x0C >> 2)",
        "Game_ScriptVarIsEqual": "Masked script variable equality test returning 1 or -1",
        "Game_ScriptVarInc": "Masked script variable increment",
    },
)
record_ports(
    GAME,
    "src/field/chapter_triggers.cpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_TestReturnPoint": "Non-Adult-Camp return-point trigger (cell 0xA1, y > 0x107fff, event 119)",
        "Scene_StepToggleLock": "Toggle-lock timer countdown clearing event flag 28 on expiry",
    },
)
record_ports(
    "emi/scenario/scena16/00",
    "src/field/chapter_triggers.cpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_TestStepNone": "SCENA16 Title Intro no-op step trigger",
        "Scene_TestArriveNone": "SCENA16 Title Intro no-op arrive trigger",
    },
)
record_ports(
    "emi/scenario/scena17/00",
    "src/field/chapter_triggers.cpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario17TestStepTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op step trigger",
        "Scene_Scenario17TestArriveTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op arrive trigger",
    },
)
record_ports(
    "emi/scenario/scena18/00",
    "src/field/chapter_triggers.cpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario18TestStepTrigger": "SCENA18 no-op step trigger",
        "Scene_Scenario18TestArriveTrigger": "SCENA18 no-op arrive trigger",
    },
)
record_ports(
    "emi/scenario/scena19/00",
    "src/field/chapter_triggers.cpp",
    "tests/story_late_adult_test.cpp",
    {
        "Scene_Scenario19TestStepTrigger": "SCENA19 no-op step trigger",
        "Scene_Scenario19TestArriveTrigger": "SCENA19 no-op arrive trigger",
    },
)
