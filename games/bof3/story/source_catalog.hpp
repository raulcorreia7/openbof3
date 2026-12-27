#pragma once

// [bof3:source_catalog] Clean-room disc archive catalog (SLUS_004.22 / SCENA00..19 / BOSS001..055 /
// AREA000..200 / BMAGIC / PLCHAR / COMMU00..05 / WORLD00..04) for runtime `trace` lookups.

#include <bof3/assets/schema/source_ref.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace bof3 {
namespace internal {

[[nodiscard]] constexpr char AsciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr bool EqualsIgnoreCase(core::StrView a, core::StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (core::usize i = 0u; i < a.size(); ++i) {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool ContainsIgnoreCase(core::StrView haystack, core::StrView needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const core::usize limit = haystack.size() - needle.size();
    for (core::usize i = 0u; i <= limit; ++i) {
        bool matched = true;
        for (core::usize j = 0u; j < needle.size(); ++j) {
            if (AsciiLower(haystack[i + j]) != AsciiLower(needle[j])) {
                matched = false;
                break;
            }
        }
        if (matched) return true;
    }
    return false;
}

[[nodiscard]] constexpr bool MatchesKind(const SourceRef& ref, core::StrView kind) noexcept {
    if (EqualsIgnoreCase(kind, "scenario") || EqualsIgnoreCase(kind, "scena")) {
        return ContainsIgnoreCase(ref.old_module, "SCENA");
    }
    if (EqualsIgnoreCase(kind, "boss")) return ContainsIgnoreCase(ref.old_module, "BOSS");
    if (EqualsIgnoreCase(kind, "area")) return ContainsIgnoreCase(ref.old_module, "AREA");
    if (EqualsIgnoreCase(kind, "bmagic") || EqualsIgnoreCase(kind, "magic")) {
        return ContainsIgnoreCase(ref.old_module, "BMAGIC") || ContainsIgnoreCase(ref.old_module, "MAGIC");
    }
    if (EqualsIgnoreCase(kind, "plchar")) return ContainsIgnoreCase(ref.old_module, "PLCHAR");
    if (EqualsIgnoreCase(kind, "commu")) return ContainsIgnoreCase(ref.old_module, "COMMU");
    if (EqualsIgnoreCase(kind, "world")) return ContainsIgnoreCase(ref.old_module, "WORLD");
    if (EqualsIgnoreCase(kind, "exe") || EqualsIgnoreCase(kind, "slus")) {
        return ContainsIgnoreCase(ref.old_module, "SLUS_004.22");
    }
    return false;
}

[[nodiscard]] constexpr bool RefMatchesQuery(const SourceRef& ref, core::StrView query) noexcept {
    return ContainsIgnoreCase(ref.id, query) || ContainsIgnoreCase(ref.old_module, query) ||
           ContainsIgnoreCase(ref.disc_path, query) || ContainsIgnoreCase(ref.old_symbol, query) ||
           ContainsIgnoreCase(ref.source_file, query);
}

inline constexpr std::array<SourceRef, 92> kSourceCatalog{{
    // --- Core Executable (SLUS_004.22) ---
    {"exe.walk_cells", "SLUS_004.22", "SLUS_004.22", "Party_GetWalkType / Area_CellIsBlocked",
     "games/bof3/assets/schema/walk_cells.hpp", 0u},
    {"exe.terrain", "SLUS_004.22", "SLUS_004.22", "Area_HeightSample / Area_HeightGet / Area_IsStepTooHighAt",
     "games/bof3/assets/schema/terrain.hpp", 1u},
    {"exe.frame_dispatch", "SLUS_004.22", "SLUS_004.22", "INPUT_GetRepeatedButtons / Area_RunFrame",
     "games/bof3/systems/core/frame_dispatch.hpp", 2u},
    {"exe.scenario_conditions", "SLUS_004.22", "SLUS_004.22", "Game_IsScenarioAtMost / Game_IsScriptVar0Equal",
     "games/bof3/systems/core/scenario_conditions.hpp", 3u},
    {"exe.scenario_variables", "SLUS_004.22", "SLUS_004.22",
     "Game_ScriptVarSet / Game_ScriptVarIsEqual / Game_ScriptVarInc", "games/bof3/systems/core/scenario_variables.hpp",
     4u},
    {"exe.progression", "SLUS_004.22", "SLUS_004.22",
     "Char_AddResistance / Char_AddPercent / Char_AbilityGetCost / Char_GetExpForLevel",
     "games/bof3/systems/party/progression.hpp", 5u},
    {"exe.emi_toc", "SLUS_004.22", "SLUS_004.22", "EMI_ReadToc / EMI_PartyFindArchive / EMI_ArchiveLoadFamily",
     "games/bof3/assets/import/streams.hpp", 6u},
    {"exe.boot", "SLUS_004.22", "SLUS_004.22", "SYS_LoadExe / SYS_StartLogo / g_LogoExePath",
     "games/bof3/assets/import/boot.cpp", 7u},

    // --- Story Scenarios (SCENA00..SCENA19) ---
    {"dauna_mine", "SCENA00", "emi/scenario/scena00/00", "dauna_mine.step_trigger / dauna_mine.cage_escape",
     "games/bof3/story/scenarios/scenarios_act1.cpp", 0u},
    {"yrall_woods", "SCENA01", "emi/scenario/scena01/00",
     "yrall_woods.position_event / yrall_woods.cell_trigger / yrall_woods.bunyan_plate",
     "games/bof3/story/scenarios/scenarios_act1.cpp", 1u},
    {"mcneil_manor", "SCENA02", "emi/scenario/scena02/00", "mcneil_manor.step_trigger",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 2u},
    {"wyndia", "SCENA03", "emi/scenario/scena03/00",
     "wyndia.step_trigger / wyndia.arrive_trigger / wyndia.cell_trigger",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 3u},
    {"momo_tower", "SCENA04", "emi/scenario/scena04/00",
     "momo_tower.step_trigger / momo_tower.position_dispatch / momo_tower.rocket_launch",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 4u},
    {"arena", "SCENA05", "emi/scenario/scena05/00", "arena.contest_step / arena.contest_cell / arena.dump_lever",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 5u},
    {"rhapala", "SCENA06", "emi/scenario/scena06/00",
     "rhapala.step_trigger / rhapala.cell_trigger / rhapala.beacon_trigger",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 6u},
    {"angel_tower", "SCENA07", "emi/scenario/scena07/00", "angel_tower.step_trigger / angel_tower.gisshan_fight",
     "games/bof3/story/scenarios/scenarios_childhood.cpp", 7u},
    {"adult_mine", "SCENA08", "emi/scenario/scena08/00", "adult_mine.step_trigger / adult_mine.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 8u},
    {"adult_wyndia", "SCENA09", "emi/scenario/scena09/00", "adult_wyndia.step_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 9u},
    {"steel_beach", "SCENA10", "emi/scenario/scena10/00", "steel_beach.step_trigger / steel_beach.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 10u},
    {"sea_crossing", "SCENA11", "emi/scenario/scena11/00", "sea_crossing.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 11u},
    {"black_ship", "SCENA12", "emi/scenario/scena12/00",
     "black_ship.step_trigger / black_ship.boost_console / black_ship.ship_switch",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 12u},
    {"dragnier", "SCENA13", "emi/scenario/scena13/00", "dragnier.step_trigger / dragnier.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 13u},
    {"caer_xhan", "SCENA14", "emi/scenario/scena14/00", "caer_xhan.step_trigger / caer_xhan.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 14u},
    {"myria_station", "SCENA15", "emi/scenario/scena15/00", "myria_station.step_trigger / myria_station.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 15u},
    {"title_intro", "SCENA16", "emi/scenario/scena16/00", "title_intro.step_none / title_intro.arrive_none",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 16u},
    {"endings", "SCENA17", "emi/scenario/scena17/00", "endings.step_trigger / endings.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 17u},
    {"scena18", "SCENA18", "emi/scenario/scena18/00", "scena18.step_trigger / scena18.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 18u},
    {"scena19", "SCENA19", "emi/scenario/scena19/00", "scena19.step_trigger / scena19.arrive_trigger",
     "games/bof3/story/scenarios/scenarios_adult.cpp", 19u},

    // --- Boss Encounters (BOSS001..BOSS055, all 35 boss encounter modules) ---
    {"boss.gary_mogu", "BOSS001", "emi/boss/boss001/13", "boss.gary_mogu.battle_event / gary_collapse / mogu_collapse",
     "games/bof3/story/encounters/bosses_handlers.cpp", 1u},
    {"boss.nue", "BOSS002", "emi/boss/boss002/00", "Boss002_NueEncounter",
     "games/bof3/story/encounters/bosses_data.cpp", 2u},
    {"boss.mine_crew", "BOSS004", "emi/boss/boss004/00", "Boss004_MineCrew",
     "games/bof3/story/encounters/bosses_data.cpp", 4u},
    {"boss.operator", "BOSS007", "emi/boss/boss007/00", "Boss007_Operator",
     "games/bof3/story/encounters/bosses_data.cpp", 7u},
    {"boss.arena_challengers", "BOSS008", "emi/boss/boss008/00", "Boss008_ArenaChallengers",
     "games/bof3/story/encounters/bosses_data.cpp", 8u},
    {"boss.amalgam", "BOSS012", "emi/boss/boss012/00", "Boss012_Amalgam", "games/bof3/story/encounters/bosses_data.cpp",
     12u},
    {"boss.balio_sunder", "BOSS013", "emi/boss/boss013/00", "Boss013_BalioSunder",
     "games/bof3/story/encounters/bosses_data.cpp", 13u},
    {"boss.rocky", "BOSS014", "emi/boss/boss014/00", "Boss014_Rocky", "games/bof3/story/encounters/bosses_data.cpp",
     14u},
    {"boss.pooch", "BOSS015", "emi/boss/boss015/00", "Boss015_Pooch", "games/bof3/story/encounters/bosses_data.cpp",
     15u},
    {"boss.mutant", "BOSS017", "emi/boss/boss017/00", "Boss017_Mutant", "games/bof3/story/encounters/bosses_data.cpp",
     17u},
    {"boss.cawer_claw", "BOSS018", "emi/boss/boss018/00", "Boss018_CawerClaw",
     "games/bof3/story/encounters/bosses_data.cpp", 18u},
    {"boss.emitai", "BOSS021", "emi/boss/boss021/00", "Boss021_Emitai", "games/bof3/story/encounters/bosses_data.cpp",
     21u},
    {"boss.contest_garr", "BOSS022", "emi/boss/boss022/00", "Boss022_ContestGarr",
     "games/bof3/story/encounters/bosses_data.cpp", 22u},
    {"boss.bully", "BOSS023", "emi/boss/boss023/00", "Boss023_Bully", "games/bof3/story/encounters/bosses_data.cpp",
     23u},
    {"boss.stallion", "BOSS024", "emi/boss/boss024/00", "Boss024_Stallion",
     "games/bof3/story/encounters/bosses_data.cpp", 24u},
    {"boss.zig_duel", "BOSS025", "emi/boss/boss025/00", "Boss025_ZigDuel",
     "games/bof3/story/encounters/bosses_data.cpp", 25u},
    {"boss.garr_arena", "BOSS028", "emi/boss/boss028/00", "Boss028_GarrArena",
     "games/bof3/story/encounters/bosses_data.cpp", 28u},
    {"boss.dolphin", "BOSS029", "emi/boss/boss029/00", "Boss029_Dolphin", "games/bof3/story/encounters/bosses_data.cpp",
     29u},
    {"boss.gisshan", "BOSS030", "emi/boss/boss030/00", "Boss030_Gisshan", "games/bof3/story/encounters/bosses_data.cpp",
     30u},
    {"boss.garr", "BOSS031", "emi/boss/boss031/00", "Boss031_Garr", "games/bof3/story/encounters/bosses_data.cpp", 31u},
    {"boss.dragon_zombie", "BOSS032", "emi/boss/boss032/00", "Boss032_DragonZombie",
     "games/bof3/story/encounters/bosses_data.cpp", 32u},
    {"boss.guardian", "BOSS033", "emi/boss/boss033/00", "Boss033_Guardian",
     "games/bof3/story/encounters/bosses_data.cpp", 33u},
    {"boss.mikba", "BOSS034", "emi/boss/boss034/00", "Boss034_Mikba / Boss034_Weretiger",
     "games/bof3/story/encounters/bosses_data.cpp", 34u},
    {"boss.gaist", "BOSS035", "emi/boss/boss035/00", "Boss035_Gaist", "games/bof3/story/encounters/bosses_data.cpp",
     35u},
    {"boss.angler", "BOSS036", "emi/boss/boss036/00", "Boss036_Angler", "games/bof3/story/encounters/bosses_data.cpp",
     36u},
    {"boss.elder", "BOSS037", "emi/boss/boss037/00", "Boss037_Elder", "games/bof3/story/encounters/bosses_data.cpp",
     37u},
    {"boss.ammonite", "BOSS038", "emi/boss/boss038/00", "Boss038_Ammonite",
     "games/bof3/story/encounters/bosses_data.cpp", 38u},
    {"boss.huge_slug", "BOSS040", "emi/boss/boss040/00", "Boss040_HugeSlug",
     "games/bof3/story/encounters/bosses_data.cpp", 40u},
    {"boss.sample4", "BOSS042", "emi/boss/boss042/00", "Boss042_Sample4", "games/bof3/story/encounters/bosses_data.cpp",
     42u},
    {"boss.manmo", "BOSS049", "emi/boss/boss049/00", "Boss049_Manmo", "games/bof3/story/encounters/bosses_data.cpp",
     49u},
    {"boss.elder_archmage", "BOSS050", "emi/boss/boss050/00", "Boss050_ElderArchmage",
     "games/bof3/story/encounters/bosses_data.cpp", 50u},
    {"boss.chimera", "BOSS051", "emi/boss/boss051/00", "Boss051_Chimera", "games/bof3/story/encounters/bosses_data.cpp",
     51u},
    {"boss.teepo", "BOSS052", "emi/boss/boss052/00", "Boss052_Teepo", "games/bof3/story/encounters/bosses_data.cpp",
     52u},
    {"boss.dragon_lord", "BOSS054", "emi/boss/boss054/00", "Boss054_DragonLord",
     "games/bof3/story/encounters/bosses_data.cpp", 54u},
    {"boss.myria", "BOSS055", "emi/boss/boss055/00", "Boss055_Myria", "games/bof3/story/encounters/bosses_data.cpp",
     55u},

    // --- Area Overlays (AREA000..AREA200) ---
    {"area.opening", "AREA000", "emi/area/area000/00", "Area000_Opening", "games/bof3/story/areas/area_catalog.cpp",
     0u},
    {"area.dauna_mine_whelp", "AREA024", "emi/area/area024/00", "AREA_ID_DAUNA_MINE_WHELP",
     "games/bof3/story/areas/area_catalog.cpp", 24u},
    {"area.dauna_mine_cage", "AREA025", "emi/area/area025/00", "Area025_DaunaMineCage",
     "games/bof3/story/areas/area_catalog.cpp", 25u},
    {"area.fishing_spot", "AREA030", "emi/world00/area030/04", "Fishing_CatchScore / Fishing_TotalScore",
     "games/bof3/systems/field/fishing_controller.cpp", 30u},
    {"area.cedar_woods", "AREA040", "emi/area/area040/00", "Area040_CedarWoods",
     "games/bof3/story/areas/area_catalog.cpp", 40u},
    {"area.mcneil_manor", "AREA055", "emi/area/area055/00", "Area055_McNeilManor",
     "games/bof3/story/areas/area_catalog.cpp", 55u},
    {"area.wyndia_castle", "AREA064", "emi/area/area064/00", "Area064_WyndiaCastle",
     "games/bof3/story/areas/area_catalog.cpp", 64u},
    {"area.angel_tower", "AREA103", "emi/area/area103/00", "Area103_MtZublo / Area_AngelTower",
     "games/bof3/story/areas/area_catalog.cpp", 103u},
    {"area.parch_shisu", "AREA140", "emi/etc/shisu/00", "Shisu_GetToppingSize / Shisu_ScoreDish",
     "games/bof3/story/areas/area_minigames.cpp", 140u},
    {"area.desert_of_death", "AREA170", "emi/area/area170/00", "Area170_DesertOfDeath",
     "games/bof3/story/areas/area_minigames.cpp", 170u},
    {"area.caer_xhan", "AREA185", "emi/area/area185/00", "Area185_CaerXhan",
     "games/bof3/story/areas/area_catalog_adult.cpp", 185u},
    {"area.myria_station", "AREA200", "emi/area/area200/00", "Area200_MyriaStation",
     "games/bof3/story/areas/area_catalog_adult.cpp", 200u},

    // --- Battle Magic, Player Characters, Fairy Village (COMMU00..05), World Map (WORLD00..04) ---
    {"bmagic.registry", "BMAGIC", "emi/bmagic/magic001..155", "BMagic_StepTick / BMagic_WhelpBreath",
     "games/bof3/story/encounters/spells_data.cpp", 0u},
    {"bmagic.childhood", "BMAGIC", "emi/bmagic/magic001..021", "ChildhoodSpells / magic020_WhelpBreath",
     "games/bof3/story/encounters/spells_effects.cpp", 20u},
    {"plchar.programs", "PLCHAR", "emi/plchar/00", "plchar.programs / party_load",
     "games/bof3/story/encounters/characters.cpp", 0u},
    {"batl.overlays", "BATL", "emi/battle/batl_ini..batl_end", "BatlIni / BatlSub / BatlEnd",
     "games/bof3/story/encounters/battle_flow.cpp", 0u},
    {"commu.hub", "COMMU00", "emi/etc/commu00/00", "Fairy_UpdateFoodStock / Commu00_VillageHub",
     "games/bof3/systems/field/fairy_village_controller.cpp", 0u},
    {"commu.jobs", "COMMU01", "emi/etc/commu01/00", "Commu01_FairyJobs",
     "games/bof3/systems/field/fairy_village_controller.cpp", 1u},
    {"commu.shops", "COMMU02", "emi/etc/commu02/00", "Commu02_FairyShops",
     "games/bof3/systems/field/fairy_village_controller.cpp", 2u},
    {"commu.expedition", "COMMU03", "emi/etc/commu03/00", "Commu03_FairyExpedition",
     "games/bof3/systems/field/fairy_village_controller.cpp", 3u},
    {"commu.casino", "COMMU04", "emi/etc/commu04/00", "Commu04_FairyCasino",
     "games/bof3/systems/field/fairy_village_controller.cpp", 4u},
    {"commu.music_gallery", "COMMU05", "emi/etc/commu05/00", "Commu05_FairyMusicGallery",
     "games/bof3/systems/field/fairy_village_controller.cpp", 5u},
    {"world.childhood", "WORLD00", "emi/world00/00", "World00_ChildhoodMap",
     "games/bof3/systems/world/world_map_controller.cpp", 0u},
    {"world.wyndia", "WORLD01", "emi/world01/00", "World01_WyndiaMap",
     "games/bof3/systems/world/world_map_controller.cpp", 1u},
    {"world.ocean", "WORLD02", "emi/world02/00", "World02_OuterSeaMap",
     "games/bof3/systems/world/world_map_controller.cpp", 2u},
    {"world.desert", "WORLD03", "emi/world03/00", "World03_DesertMap",
     "games/bof3/systems/world/world_map_controller.cpp", 3u},
    {"world.caer_xhan", "WORLD04", "emi/world04/00", "World04_CaerXhanMap",
     "games/bof3/systems/world/world_map_controller.cpp", 4u},
}};

} // namespace internal

[[nodiscard]] constexpr std::span<const SourceRef> AllSourceRefs() noexcept {
    return internal::kSourceCatalog;
}

[[nodiscard]] constexpr std::optional<SourceRef> FindSourceByID(core::StrView id) noexcept {
    for (const auto& ref : internal::kSourceCatalog) {
        if (internal::EqualsIgnoreCase(ref.id, id)) return ref;
    }
    return std::nullopt;
}

[[nodiscard]] constexpr std::optional<SourceRef> FindSourceByOldSymbol(core::StrView symbol) noexcept {
    if (symbol.empty()) return std::nullopt;
    for (const auto& ref : internal::kSourceCatalog) {
        if (internal::ContainsIgnoreCase(ref.old_symbol, symbol)) return ref;
    }
    return std::nullopt;
}

[[nodiscard]] constexpr std::optional<SourceRef> FindSourceByModule(core::StrView module_name) noexcept {
    if (module_name.empty()) return std::nullopt;
    for (const auto& ref : internal::kSourceCatalog) {
        if (internal::EqualsIgnoreCase(ref.old_module, module_name)) return ref;
    }
    return std::nullopt;
}

[[nodiscard]] constexpr std::optional<SourceRef> FindSourceByRetailIndex(core::StrView kind,
                                                                         core::u32 retail_id) noexcept {
    for (const auto& ref : internal::kSourceCatalog) {
        if (ref.retail_id == retail_id && internal::MatchesKind(ref, kind)) return ref;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::vector<SourceRef> SearchSourceRefs(core::StrView query) {
    std::vector<SourceRef> out;
    if (query.empty()) {
        out.assign(internal::kSourceCatalog.begin(), internal::kSourceCatalog.end());
        return out;
    }
    for (const auto& ref : internal::kSourceCatalog) {
        if (internal::RefMatchesQuery(ref, query)) out.push_back(ref);
    }
    return out;
}

} // namespace bof3

namespace bof3::story {
using ::bof3::AllSourceRefs;
using ::bof3::FindSourceByID;
using ::bof3::FindSourceByModule;
using ::bof3::FindSourceByOldSymbol;
using ::bof3::FindSourceByRetailIndex;
using ::bof3::SearchSourceRefs;
using ::bof3::SourceRef;
} // namespace bof3::story
