"""Curated parity-port records included in the source-map database."""

from .model import EXE, GAME, SCENE

PORTS = [
    (
        SCENE,
        "Scene_TestStepTrigger",
        "compat/include/bof3/compat/mine.hpp",
        "compat/tests/mine_test.cpp",
        "Mine movement triggers, optional native comparison",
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
SPELLS = "emi/battle/battle/15"
FIELD_TEST = "legacy/tests/areas_enumerating_parity_test.cpp"

record_ports(
    "emi/etc/game/01",
    "include/bof3/title_sequence.hpp",
    "compat/tests/input_test.cpp",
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
    "compat/tests/input_test.cpp",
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
    "include/bof3/name_editor.hpp",
    "compat/tests/input_test.cpp",
    {
        "Menu_NameEntryPick": "Grid navigation, draft edits, sounds and name confirmation",
    },
)
record_ports(
    WOODS,
    "compat/include/bof3/compat/woods.hpp",
    "compat/tests/woods_test.cpp",
    {
        "Scene_StartPositionEvent": "All seven SCENA01 area position guards, optional native comparison",
        "Scene_CheckWoodsCell": "Cedar Woods cell interaction probe (g_SceneWoodsCellTriggers), optional native comparison",
        "Scene_BunyanPlateBegin": "Bunyan cabin door lockpick trigger (flags 3 & !4), optional native comparison",
    },
)
record_ports(
    GAME,
    "compat/include/bof3/compat/cell.hpp",
    "compat/tests/mine_test.cpp",
    {
        "Party_GetWalkType": "Split-layer 0x20/0x21 player walkability rule (func_801BB2B8)",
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
    "emi/etc/shop/00",
    "compat/include/bof3/compat/shop.hpp",
    "compat/tests/shop_test.cpp",
    {
        "Shop_GetSellPrice": "Standard resale and antique item range",
        "Shop_ApplyPercent": "Integer purchase price at 70, 80 and 100 percent",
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
    GAME,
    "compat/include/bof3/compat/cell.hpp",
    "compat/tests/mine_test.cpp",
    {
        "Area_CellIsBlocked": "Static collision for all 256 map cell codes",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/height.hpp",
    "compat/tests/height_test.cpp",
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
    "compat/tests/height_test.cpp",
    {
        "Area_IsStepTooHighAt": "Height step threshold (> 0x40 on step flag), verified against native decomp",
    },
)
record_ports(
    SPELLS,
    "compat/include/bof3/compat/dragon.hpp",
    "compat/tests/dragon_test.cpp",
    {
        "Battle_CalcHeal": "Healing and undead holy-damage scaling table, verified against native decomp",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/progression.hpp",
    "compat/tests/progression_test.cpp",
    {
        "Char_AddResistance": "Bounded resistance rank delta (cap 6, floor 0, zero sets 7 absorb), verified against native decomp",
        "Char_AddPercent": "Bounded 0..100 stat percentage delta, verified against native decomp",
        "Char_AbilityGetCost": "Spirit Ring (1/2 rounded up) and Shaman's Ring (3/4 rounded up) AP cost scaling, verified against native decomp",
    },
)
record_ports(
    "emi/etc/shop/00",
    "compat/include/bof3/compat/progression.hpp",
    "compat/tests/progression_test.cpp",
    {
        "Char_GetExpForLevel": "Cumulative EXP threshold table lookup up to level 99, verified against native decomp",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/emi.hpp",
    "compat/tests/emi_test.cpp",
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
    "compat/tests/input_test.cpp",
    {
        "INPUT_GetRepeatedButtons": "Edge fire, 12-frame hold delay, 3-frame repeat cadence, chord overlap and release, verified against native decomp",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/render.hpp",
    "compat/tests/render_test.cpp",
    {
        "Area_PaletteCycle": "0x80 animated CLUT palette strip cycling, verified against native decomp",
        "Area_PaletteApplyTint": "12-plane 5-bit channel palette tint shifting and clamping, verified against native decomp",
    },
)
record_ports(
    "emi/world00/area030/04",
    "compat/include/bof3/compat/activities.hpp",
    "compat/tests/activities_test.cpp",
    {
        "Fishing_CatchScore": "Length-to-limit tenths scaling, verified against native decomp",
        "Fishing_TotalScore": "32-species 16-bit total score sum, verified against native decomp",
    },
)
record_ports(
    "emi/etc/commu00/00",
    "compat/include/bof3/compat/activities.hpp",
    "compat/tests/activities_test.cpp",
    {
        "Fairy_UpdateFoodStock": "5-battle interval hunter food yield minus 2 per fairy clamped 0..99, verified against native decomp",
    },
)
record_ports(
    "emi/etc/shisu/00",
    "compat/include/bof3/compat/activities.hpp",
    "compat/tests/activities_test.cpp",
    {
        "Shisu_GetToppingSize": "Mackerel length thresholds 9..16, verified against native decomp",
        "Shisu_ScoreDish": "Four-ratio weighted Shisu score formula, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena02/00",
    "compat/include/bof3/compat/manor_wyndia.hpp",
    "compat/tests/manor_wyndia_test.cpp",
    {
        "Scene_CheckManorStep": "All SCENA02 McNeil Manor, Courtyard, Roof and Bunyan step guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena03/00",
    "compat/include/bof3/compat/manor_wyndia.hpp",
    "compat/tests/manor_wyndia_test.cpp",
    {
        "Scene_CheckWyndiaStep": "All six SCENA03 Wyndia/Basement/Genmel/Myrneg/Eygnock/Boumore step guards, verified against native decomp",
        "Scene_CheckWyndiaArrive": "Mt. Boumore 2nd arrive guard (Scene_MountBoumoreSecondBegin), verified against native decomp",
        "Scene_CheckWyndiaCell": "Mt. Boumore burst cell probe (g_SceneWyndiaCellTriggers), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena04/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tests/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckTowerStep": "Momo's Tower 1F facing/position step guards, verified against native decomp",
        "Scene_DispatchByPosition": "Momo's Tower Top rocket launch cell probe (g_ScenePositions), verified against native decomp",
        "Scene_BeginRocketLaunch": "Rocket launch trigger (scene 2 step 0), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena05/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tests/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckContestStep": "Plant, Dump, Maekyss Gorge, Cafe and Contest Outer step guards, verified against native decomp",
        "Scene_CheckContestCell": "Dump lever and gate cell probes (g_SceneDumpCellTriggers), verified against native decomp",
        "Scene_PullDumpLever": "Dump lever event flag 0x26 trigger, verified against native decomp",
        "Scene_OpenDumpGate": "Dump gate event flag 0x25 trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena06/00",
    "compat/include/bof3/compat/tower_contest_rhapala.hpp",
    "compat/tests/tower_contest_rhapala_test.cpp",
    {
        "Scene_CheckRhapalaStep": "Wyndia Castle, Rhapala, Maekyss Gorge, Lighthouse and Dock step guards, verified against native decomp",
        "Scene_CheckRhapalaCell": "Lighthouse Flame Chrysm, Generator and Beacon cell probes, verified against native decomp",
        "Scene_CheckFlameChrysm": "Lighthouse Flame Chrysm inventory check trigger, verified against native decomp",
        "Scene_TriggerGenerator": "Lighthouse generator trigger (flag 39), verified against native decomp",
        "Scene_TriggerBeacon": "Lighthouse beacon state selection (flags 0x27/0x2c + event flags 5/6), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena07/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/tests/angel_adult_factory_test.cpp",
    {
        "Scene_CheckAngelStep": "Urkan Tapa, Angel Tower, Garr Fight, Tidal Caves and Dolphin step guards, verified against native decomp",
        "Scene_BeginGisshanFight": "Mt. Zublo Gisshan arrive trigger (AREA103), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena08/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/tests/angel_adult_factory_test.cpp",
    {
        "Scene_CheckAdultStep": "Dauna Mine Adult and Mt. Levett step guards, verified against native decomp",
        "Scene_CheckAdultArrive": "Dauna Mine, Cedar Woods House, Manor, Ogre Road and Mikba Checkpoint arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena09/00",
    "compat/include/bof3/compat/angel_adult_factory.hpp",
    "compat/tests/angel_adult_factory_test.cpp",
    {
        "Scene_Scenario9TestStepTrigger": "Wyndia, Rhapala, Plant, Durandal, Hidden Factory and Angel Tower door step guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena10/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/tests/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario10TestStepTrigger": "Steel Beach, Angel Tower, Cliff Gaist and Machine Guild Dock step guards, verified against native decomp",
        "Scene_Scenario10TestArriveTrigger": "Junk Town, Tidal Caves, Cliff Gaist and Guild Dock arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena11/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/tests/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario11TestArriveTrigger": "Steel Beach Map facing-aware sea arrive guard, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena12/00",
    "compat/include/bof3/compat/sea_voyage_ship.hpp",
    "compat/tests/sea_voyage_ship_test.cpp",
    {
        "Scene_Scenario12TestStepTrigger": "Black Ship Ammonite, Boat, Boost Counter and Ship Deck step guards, verified against native decomp",
        "Scene_Scenario12TestArriveTrigger": "Steel Beach Map revisit arrive guard, verified against native decomp",
        "Scene_Scenario12TestCellTrigger": "Black Ship Boost Console and Ship Switch cell probes (g_SceneTriggerCells), verified against native decomp",
        "Scene_CheckBoostConsole": "Boost Console Momo-leader branch (scene 5 step 5 vs step 0), verified against native decomp",
        "Scene_ToggleShipSwitch": "Black Ship switch cell guard (flag 42 -> scene 7 step 0), verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena13/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/tests/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario13TestStepTrigger": "Freighter, Portal, Steel Grave, Dragnier Surface, Elder Fight, Colony and Kombinat step guards, verified against native decomp",
        "Scene_Scenario13TestArriveTrigger": "Dragnier Surface exit and Colony Outside arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena14/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/tests/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario14TestStepTrigger": "Caer Xhan Lift and Desert Camp 0xA6 sand-pit step guards, verified against native decomp",
        "Scene_Scenario14TestArriveTrigger": "Ryu Dream First/Last, Caer Xhan Lift, Eden Teepo and Desert Camp arrive guards, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena15/00",
    "compat/include/bof3/compat/dragnier_desert_myria.hpp",
    "compat/tests/dragnier_desert_myria_test.cpp",
    {
        "Scene_Scenario15TestStepTrigger": "Myria Station After Samples and Myria Room character-swap step guards, verified against native decomp",
        "Scene_Scenario15TestArriveTrigger": "Myria Room visions and party-reunion Teepo/Myria arrive guards, verified against native decomp",
    },
)
record_ports(
    EXE,
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/tests/epilogue_state_test.cpp",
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
    "compat/tests/epilogue_state_test.cpp",
    {
        "Scene_TestReturnPoint": "Non-Adult-Camp return-point trigger (cell 0xA1, y > 0x107fff, event 119), verified against native decomp",
        "Scene_StepToggleLock": "Toggle-lock timer countdown clearing event flag 28 on expiry, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena16/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/tests/epilogue_state_test.cpp",
    {
        "Scene_TestStepNone": "SCENA16 Title Intro no-op step trigger, verified against native decomp",
        "Scene_TestArriveNone": "SCENA16 Title Intro no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena17/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/tests/epilogue_state_test.cpp",
    {
        "Scene_Scenario17TestStepTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op step trigger, verified against native decomp",
        "Scene_Scenario17TestArriveTrigger": "SCENA17 Epilogue/Credits/Clear Save no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena18/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/tests/epilogue_state_test.cpp",
    {
        "Scene_Scenario18TestStepTrigger": "SCENA18 no-op step trigger, verified against native decomp",
        "Scene_Scenario18TestArriveTrigger": "SCENA18 no-op arrive trigger, verified against native decomp",
    },
)
record_ports(
    "emi/scenario/scena19/00",
    "compat/include/bof3/compat/epilogue_state.hpp",
    "compat/tests/epilogue_state_test.cpp",
    {
        "Scene_Scenario19TestStepTrigger": "SCENA19 no-op step trigger, verified against native decomp",
        "Scene_Scenario19TestArriveTrigger": "SCENA19 no-op arrive trigger, verified against native decomp",
    },
)
