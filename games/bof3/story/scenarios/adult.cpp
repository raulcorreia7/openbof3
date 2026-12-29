// [bof3:story.adult] Adult chapters: Timeskip -> Myria Station, Ending Credits, and NG+ (SCENA08..SCENA19).
// Source: bof3-decomp src/overlays/scenario/scena08/00/ .. scena19/00/
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/core/dispatch_table.hpp>

#include <array>

namespace bof3::story {
namespace {

struct AdultUiConfig {
    i32 ot_z_front = 12;
    u32 layer_ui = 4u;
    f32 screen_w = 320.0f;
    f32 top_bar_h = 24.0f;
    f32 credits_x = 16.0f;
    f32 glyph_sz = 16.0f;
    f32 emblem_sz = 64.0f;
    f32 emblem_x = 128.0f;
    f32 emblem_y = 88.0f;
    u8 dim = 0x40u;
    u8 bright = 0xE0u;
    u64 credits_font_tex = 0x43524544u;
    u64 ending_emblem_tex = 0x454D424Cu;
    u64 grayscale_owner = 0x53433135u;
    u64 palette_restore_owner = 0x53433136u;
    i32 grayscale_shade = 96;
    u16 flyover_ticks = 4u;
    u8 default_credit_lines = 32u;
    u8 collapse_pulses = 3u;
    u8 ship_parts_required = 5u;
    u8 boost_target_ticks = 12u;
    u32 pad_r1_mask = 0x0800u;
    u32 debug_spawn_sfx = 0x2Fu;
    u32 guild_deis_sfx = 6u;
    u32 ship_switch_sfx = 3u;
    u16 ship_switch_palette = 0x10u;
    u32 mikba_bgm = 0x73u;
    u32 factory_bgm = 0x61u;
    u32 black_ship_bgm = 0x8Bu;
    u32 black_ship_boss_bgm = 0x8Fu;
    u32 dragnier_elder_bgm = 0x6Fu;
    u32 myria_sample_bgm = 0x5Fu;
    u32 myria_teepo_bgm = 0x82u;
    u32 myria_choice_bgm = 0xA2u;
    u32 ending_credits_bgm = 0xA0u;
};
constexpr AdultUiConfig kAdultUi{};
constexpr u8 kTimeskipBannerStep = 3u;
constexpr u8 kTimeskipWeretigerStep = 4u;
constexpr u8 kTimeskipMikbaStep = 5u;
constexpr u8 kMyriaCollapseStep = 4u;
constexpr u8 kMyriaVisionsStep = 8u;
constexpr u8 kMyriaReiRoomStep = 9u;
constexpr u8 kMyriaPecoRoomStep = 13u;
constexpr u8 kCreditsEmblemStep = 3u;
constexpr u8 kCreditsFinishStep = 4u;
constexpr i32 kNewGamePlusProbeCode = 3;

[[nodiscard]] bool HasRequiredShipParts(const ScenarioHost& host) noexcept {
    if (host.state.script_vars[0] >= kAdultUi.ship_parts_required) return true;
    return host.ItemCount(kStoryItem.cat_item, kStoryItem.part_a) >= 2u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.part_c) >= 3u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.part_d) >= 2u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.part_f) >= 1u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.part_h) >= 2u;
}

[[nodiscard]] bool HasAllShisuIngredients(const ScenarioHost& host) noexcept {
    return host.ItemCount(kStoryItem.cat_item, kStoryItem.shaly_seed) > 0u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.vinegar) > 0u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.horseradish) > 0u &&
           host.ItemCount(kStoryItem.cat_item, kStoryItem.mackerel) > 0u;
}

constexpr ScenarioBeatSpec Beat(u8 step, Area area, Cell trigger, StoryFlag flag = StoryFlag::None,
                                Encounter battle = Encounter::None, Location warp = {Area::None, {}},
                                Chapter advance = Chapter::None, Area alt_area = Area::None, u32 msg_id = 0u,
                                bool shake = false, Bgm bgm_on_enter = Bgm::None, Bgm bgm_on_complete = Bgm::None,
                                u32 sfx_raw = 0u, SceneEffectKind fx_kind = SceneEffectKind::None, u16 trigger_w = 1u,
                                u16 trigger_h = 1u, u16 reward_cat = 0u, u16 reward_id = 0u, u32 reward_count = 0u,
                                u32 xa_id = 0u, u16 palette_id = 0u) noexcept {
    return {step,
            area,
            alt_area,
            trigger,
            flag,
            StoryFlag::None,
            msg_id,
            battle,
            warp.area,
            warp.cell,
            PartyPreset::None,
            palette_id,
            Sfx::None,
            xa_id,
            advance,
            shake,
            false,
            {},
            bgm_on_enter,
            bgm_on_complete,
            sfx_raw,
            static_cast<u8>(fx_kind),
            StoryFlag::None,
            0u,
            0u,
            0u,
            reward_cat,
            reward_id,
            reward_count,
            0u,
            trigger_w,
            trigger_h,
            kTriggerFacingAny,
            0u};
}

template <const ScenarioTableSpec& Table, void (*CustomDispatch)(ScenarioHost&, u8) = nullptr,
          void (*CustomInit)(ScenarioHost&) = nullptr, i32 (*CustomProbe)(ScenarioHost&, u16, u16) = nullptr>
struct AdultChapterBind {
    static void Init(ScenarioHost& host) {
        if constexpr (CustomInit != nullptr)
            CustomInit(host);
        else
            InitScenarioTable(host, Table);
    }
    static void Dispatch(ScenarioHost& host, u8 step) {
        if constexpr (CustomDispatch != nullptr)
            CustomDispatch(host, step);
        else
            DispatchScenarioTable(host, Table, step);
    }
    static void Frame(ScenarioHost& host) {
        ++host.state.frame_count;
        if (host.state.step != 0u) Dispatch(host, host.state.step);
    }
    static i32 Probe(ScenarioHost& host, u16 x, u16 y) {
        if constexpr (CustomProbe != nullptr)
            return CustomProbe(host, x, y);
        else
            return ProbeScenarioTable(host, Table, x, y);
    }
    static ScenarioProgram Make(StrView slug) {
        return {Id(Table.chapter),
                Str{slug},
                Table.bgm,
                Table.initial_party,
                {Table.beats.begin(), Table.beats.end()},
                {},
                nullptr,
                Init,
                Frame,
                Probe,
                Dispatch};
    }
};

constexpr Location kNoWarp{Area::None, {}};

// --- SCENA08..SCENA19 Declarative Tables ---
constexpr std::array<ScenarioBeatSpec, 5u> kAdultTimeskipBeats{{
    Beat(1u, Area::DaunaMineAdult, {51u, 39u}, StoryFlag::AdultZombieDragonCleared, Encounter::ZombieDragon, kNoWarp,
         Chapter::None, Area::McNeilFarm),
    Beat(2u, Area::OgreRoad, {47u, 31u}, StoryFlag::AdultReiReunited, Encounter::None, kNoWarp, Chapter::None,
         Area::None, 1u),
    Beat(3u, Area::GarrTemple, {28u, 3u}, StoryFlag::AdultGarrTempleCleared, Encounter::None, kNoWarp,
         Chapter::HiddenFactory),
    Beat(kTimeskipWeretigerStep, Area::OgreRoad, {67u, 56u}, kStoryFlagExt.adult_weretiger_guardian_defeated,
         kStoryEncounter.guardian, kNoWarp, Chapter::None, Area::None, 0u, true, Bgm::None, Bgm::None, 0u,
         SceneEffectKind::None, 3u, 3u),
    Beat(kTimeskipMikbaStep, kStoryArea.mikba_checkpoint, {21u, 25u}, kStoryFlagExt.adult_mikba_defeated,
         kStoryEncounter.mikba, kNoWarp, Chapter::None, Area::OgreRoad, 9u, true, static_cast<Bgm>(kAdultUi.mikba_bgm),
         Bgm::None, 0u, SceneEffectKind::None, 3u, 3u, 0u, 0u, 0u, 3u),
}};
constexpr ScenarioTableSpec kAdultTimeskipTable{Chapter::AdultTimeskip, Bgm::AdultMine, PartyPreset::AdultCore,
                                                kAdultTimeskipBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kHiddenFactoryBeats{{
    Beat(1u, Area::HiddenFactorySlug, {18u, 14u}, StoryFlag::HiddenFactoryCleared, kStoryEncounter.huge_slug, kNoWarp,
         Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.factory_bgm)),
    Beat(2u, Area::YggdrasilWyndia, {24u, 16u}, StoryFlag::YggdrasilCommuneDone, Encounter::None, kNoWarp,
         Chapter::SeaAndGuild),
}};
constexpr ScenarioTableSpec kHiddenFactoryTable{Chapter::HiddenFactory, Bgm::Factory, PartyPreset::AdultCore,
                                                kHiddenFactoryBeats};

constexpr std::array<ScenarioBeatSpec, 7u> kSeaAndGuildBeats{{
    Beat(1u, Area::CliffGaist, {20u, 12u}, StoryFlag::GaistDefeated, kStoryEncounter.gaist, kNoWarp, Chapter::None,
         Area::None, 0u, false, Bgm::None, Bgm::None, kAdultUi.guild_deis_sfx, SceneEffectKind::BandOrbit),
    Beat(2u, Area::SteelGrave, kLocations.machine_guild_dock.cell, StoryFlag::ShipPartsComplete, Encounter::None,
         kLocations.machine_guild_dock, Chapter::ShisuVoyage, Area::MachineGuildDock, 0u, true),
    Beat(3u, kStoryArea.garr_deis_scene, {25u, 18u}, kStoryFlagExt.garr_flashback_cleared, Encounter::None,
         {kStoryArea.angel_tower_outside, {72u, 88u}}, Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 0u,
         SceneEffectKind::BandOrbit, 2u, 2u),
    Beat(4u, kStoryArea.deis_room, {56u, 36u}, kStoryFlagExt.deis_meeting_cleared, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, static_cast<Bgm>(0x7Bu), Bgm::None, kAdultUi.guild_deis_sfx,
         SceneEffectKind::BandOrbit, 2u, 2u),
    Beat(5u, kStoryArea.angel_tower_outside, {34u, 60u}, kStoryFlagExt.angel_tower_keys_unlocked, Encounter::None,
         kNoWarp, Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 0u, SceneEffectKind::None, 4u, 5u),
    Beat(6u, kStoryArea.steel_beach, {1u, 107u}, kStoryFlagExt.angler_defeated, kStoryEncounter.angler,
         {kStoryArea.steel_beach, {25u, 24u}}, Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 7u,
         SceneEffectKind::None, 4u, 4u),
    Beat(7u, Area::MachineGuildDock, {81u, 9u}, kStoryFlagExt.dock_briefing_cleared, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 0u, SceneEffectKind::None, 2u, 2u,
         kStoryItem.cat_vital, kStoryItem.vital_memo, 1u, 2u),
}};
constexpr ScenarioTableSpec kSeaAndGuildTable{Chapter::SeaAndGuild, Bgm::GuildDock, PartyPreset::GarrFlashback,
                                              kSeaAndGuildBeats};

constexpr std::array<ScenarioTriggerRect, 2u> kSeaAndGuildRects{{
    {.area = kStoryArea.angel_tower_outside,
     .x_min = 34u,
     .y_min = 60u,
     .x_max = 37u,
     .y_max = 64u,
     .unless_flag = kStoryFlagExt.angel_tower_keys_unlocked,
     .step = 5u,
     .result = 4},
    {.area = kStoryArea.angel_tower_outside,
     .x_min = 69u,
     .y_min = 35u,
     .x_max = 69u,
     .y_max = 36u,
     .unless_flag = kStoryFlagExt.angel_tower_keys_unlocked,
     .step = 5u,
     .result = 4},
}};

constexpr std::array<ScenarioBeatSpec, 4u> kShisuVoyageBeats{{
    Beat(1u, Area::ParchShisu, {14u, 10u}, StoryFlag::ShisuDishServed, Encounter::None, kNoWarp, Chapter::None,
         Area::None, 0u, false, Bgm::None, Bgm::None, 1u),
    Beat(2u, Area::ZigBoat, {16u, 20u}, StoryFlag::ZigBoatCrossed, Encounter::None, kLocations.black_ship_boost,
         Chapter::BlackShip),
    Beat(3u, kStoryArea.cafe, {48u, 25u}, kStoryFlagExt.shisu_cafe_cleared, Encounter::None,
         {Area::ParchShisu, {41u, 84u}}, Chapter::None, Area::ParchShisu, 53u, false, Bgm::None, Bgm::None, 0u,
         SceneEffectKind::None, 2u, 2u),
    Beat(4u, kStoryArea.legendary_mariner_hut, {36u, 37u}, kStoryFlagExt.shisu_mariner_cleared, Encounter::None,
         kNoWarp, Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 0u, SceneEffectKind::None, 2u, 2u),
}};
constexpr ScenarioTableSpec kShisuVoyageTable{Chapter::ShisuVoyage, Bgm::SeaVoyage, PartyPreset::AdultCore,
                                              kShisuVoyageBeats};

constexpr std::array<ScenarioBeatSpec, 3u> kBlackShipBeats{{
    Beat(1u, Area::BlackShipBoost, kLocations.black_ship_boost.cell, StoryFlag::BlackShipBoostCleared, Encounter::None,
         kNoWarp, Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.black_ship_bgm)),
    Beat(2u, Area::BlackShipAmmonite, {26u, 18u}, StoryFlag::AmmoniteDefeated, kStoryEncounter.ammonite, kNoWarp,
         Chapter::Dragnier, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.black_ship_boss_bgm)),
    Beat(3u, Area::BlackShipAmmonite, {28u, 1u}, kStoryFlagExt.black_ship_switch_toggled, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, kAdultUi.ship_switch_sfx, SceneEffectKind::None,
         2u, 3u, 0u, 0u, 0u, 0u, kAdultUi.ship_switch_palette),
}};
constexpr ScenarioTableSpec kBlackShipTable{Chapter::BlackShip, Bgm::BlackShip, PartyPreset::AdultCore,
                                            kBlackShipBeats};

constexpr std::array<ScenarioTriggerRect, 4u> kBlackShipRects{{
    {.area = Area::BlackShipBoost,
     .x_min = 9u,
     .y_min = 89u,
     .x_max = 9u,
     .y_max = 91u,
     .unless_flag = StoryFlag::BlackShipBoostCleared,
     .step = 1u,
     .result = 0},
    {.area = Area::BlackShipBoost,
     .x_min = 28u,
     .y_min = 7u,
     .x_max = 64u,
     .y_max = 11u,
     .unless_flag = StoryFlag::BlackShipBoostCleared,
     .step = 1u,
     .result = 0},
    {.area = Area::BlackShipAmmonite,
     .x_min = 57u,
     .y_min = 71u,
     .x_max = 58u,
     .y_max = 72u,
     .unless_flag = kStoryFlagExt.black_ship_switch_toggled,
     .step = 3u,
     .result = 2},
    {.area = Area::BlackShipAmmonite,
     .x_min = 54u,
     .y_min = 63u,
     .x_max = 55u,
     .y_max = 64u,
     .unless_flag = kStoryFlagExt.black_ship_switch_toggled,
     .step = 3u,
     .result = 2},
}};

constexpr std::array<ScenarioBeatSpec, 2u> kDragnierBeats{{
    Beat(1u, Area::ContainerYard, {30u, 16u}, StoryFlag::ContainerYardCleared, Encounter::None,
         kLocations.dragnier_surface),
    Beat(2u, Area::DragnierElder, kLocations.dragnier_surface.cell, StoryFlag::DragnierElderDefeated,
         kStoryEncounter.elder, kNoWarp, Chapter::DesertCaerXhan, Area::DragnierSurface, 0u, false,
         static_cast<Bgm>(kAdultUi.dragnier_elder_bgm)),
}};
constexpr ScenarioTableSpec kDragnierTable{Chapter::Dragnier, Bgm::Dragnier, PartyPreset::AdultCore, kDragnierBeats};

constexpr std::array<ScenarioBeatSpec, 5u> kDesertCaerXhanBeats{{
    Beat(1u, Area::Oasis, kLocations.desert_start.cell, StoryFlag::None, Encounter::None, kLocations.desert_start),
    Beat(2u, Area::DesertManmo, {22u, 16u}, StoryFlag::DesertCrossed, kStoryEncounter.manmo, kNoWarp, Chapter::None,
         Area::DesertOfDeath),
    Beat(3u, Area::CaerXhanLift, {18u, 12u}, StoryFlag::CaerXhanLiftCleared, Encounter::None, kLocations.myria_workers,
         Chapter::MyriaStation, Area::CaerXhanLiftRide),
    Beat(4u, Area::EdenTeepo, {44u, 39u}, kStoryFlagExt.arwan_defeated, kStoryEncounter.chimera, kNoWarp, Chapter::None,
         Area::None, 0u, false, static_cast<Bgm>(0x9Fu), Bgm::None, 0u, SceneEffectKind::None, 2u, 2u),
    Beat(5u, Area::EdenTeepo, {37u, 39u}, kStoryFlagExt.dragon_lord_defeated, kStoryEncounter.dragon_lord, kNoWarp,
         Chapter::MyriaStation, Area::None, 42u, true, static_cast<Bgm>(0x9Fu), Bgm::None, 0u,
         SceneEffectKind::OrbPortal, 2u, 2u, kStoryItem.cat_vital, kStoryItem.vital_card_key_a, 1u, 2u),
}};
constexpr ScenarioTableSpec kDesertCaerXhanTable{Chapter::DesertCaerXhan, Bgm::Desert, PartyPreset::AdultCore,
                                                 kDesertCaerXhanBeats};

constexpr std::array<ScenarioBeatSpec, 12u> kMyriaStationBeats{{
    Beat(1u, Area::MyriaChimera, kLocations.myria_workers.cell, StoryFlag::MyriaChimeraDefeated,
         kStoryEncounter.chimera, kNoWarp, Chapter::None, Area::None, 0u, false,
         static_cast<Bgm>(kAdultUi.myria_sample_bgm), Bgm::None, 0u, SceneEffectKind::FanPortal),
    Beat(2u, Area::EdenTeepo, {24u, 14u}, StoryFlag::MyriaTeepoDefeated, kStoryEncounter.teepo, kNoWarp, Chapter::None,
         Area::MyriaAfterSamples, 0u, false, static_cast<Bgm>(kAdultUi.myria_teepo_bgm), Bgm::None, 0u,
         SceneEffectKind::OrbPortal),
    Beat(3u, Area::MyriaStationRoom, {49u, 40u}, StoryFlag::MyriaEscapeComplete, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.myria_choice_bgm), Bgm::None, 0u,
         SceneEffectKind::GlowScan),
    Beat(5u, Area::MyriaWorkers, {7u, 19u}, kStoryFlagExt.myria_sample4_defeated, kStoryEncounter.sample_4, kNoWarp,
         Chapter::None, Area::MyriaAfterSamples, 0u, false, static_cast<Bgm>(kAdultUi.myria_sample_bgm), Bgm::None, 0u,
         SceneEffectKind::None, 2u, 2u),
    Beat(6u, Area::MyriaChimera, {28u, 22u}, kStoryFlagExt.myria_archmage_defeated, kStoryEncounter.elder_archmage,
         kNoWarp, Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.myria_sample_bgm), Bgm::None, 0u,
         SceneEffectKind::FanPortal, 2u, 2u),
    Beat(7u, Area::EdenTeepo, {37u, 39u}, kStoryFlagExt.dragon_lord_defeated, kStoryEncounter.dragon_lord, kNoWarp,
         Chapter::None, Area::None, 0u, true, static_cast<Bgm>(kAdultUi.myria_teepo_bgm), Bgm::None, 0u,
         SceneEffectKind::OrbPortal, 2u, 2u),
    Beat(kMyriaVisionsStep, Area::MyriaAfterSamples, {46u, 109u}, StoryFlag::None, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, Bgm::None, Bgm::None, 0u, SceneEffectKind::BandOrbit, 2u, 2u),
    Beat(kMyriaReiRoomStep, Area::MyriaStationRoom, {10u, 12u}, kStoryFlagExt.myria_rei_room_visited),
    Beat(10u, Area::MyriaStationRoom, {14u, 12u}, kStoryFlagExt.myria_garr_room_visited),
    Beat(11u, Area::MyriaStationRoom, {18u, 12u}, kStoryFlagExt.myria_nina_room_visited),
    Beat(12u, Area::MyriaStationRoom, {22u, 12u}, kStoryFlagExt.myria_momo_room_visited),
    Beat(kMyriaPecoRoomStep, Area::MyriaStationRoom, {26u, 12u}, kStoryFlagExt.myria_peco_room_visited),
}};
constexpr ScenarioTableSpec kMyriaStationTable{Chapter::MyriaStation, Bgm::MyriaStation, PartyPreset::AdultCore,
                                               kMyriaStationBeats};

constexpr std::array<ScenarioBeatSpec, 1u> kAdultTransitionBeats{{
    Beat(1u, Area::DaunaMineEntrance, kLocations.dauna_mine_entrance.cell, StoryFlag::None, Encounter::None,
         kLocations.dauna_mine_entrance),
}};
constexpr ScenarioTableSpec kAdultTransitionTable{Chapter::AdultTransition, Bgm::TitleSetup,
                                                  PartyPreset::YoungRyuTeepoRei, kAdultTransitionBeats};

constexpr std::array<ScenarioBeatSpec, 1u> kEndingCreditsBeats{{
    Beat(1u, Area::EndGameSave, kLocations.end_game_save.cell),
}};
constexpr ScenarioTableSpec kEndingCreditsTable{Chapter::EndingCredits, Bgm::Ending, PartyPreset::AdultCore,
                                                kEndingCreditsBeats};

constexpr std::array<ScenarioBeatSpec, 1u> kPostGameRematchBeats{{
    Beat(1u, Area::MyriaStationRoom, {49u, 40u}, StoryFlag::None, kStoryEncounter.myria),
}};
constexpr ScenarioTableSpec kPostGameRematchTable{Chapter::PostGameRematch, Bgm::ClearSave,
                                                  PartyPreset::YoungRyuTeepoRei, kPostGameRematchBeats};

constexpr std::array<ScenarioBeatSpec, 1u> kNewGamePlusBeats{{
    Beat(1u, kClearSave.spawn.area, kClearSave.spawn.cell, StoryFlag::NewGamePlusArmed, Encounter::None,
         kLocations.dauna_mine_entrance, Chapter::DaunaMine),
}};
constexpr ScenarioTableSpec kNewGamePlusTable{Chapter::NewGamePlus, Bgm::ClearSave, PartyPreset::YoungRyuTeepoRei,
                                              kNewGamePlusBeats};

// --- Bespoke Chapter Hooks ---
void DispatchAdultTimeskip(ScenarioHost& host, u8 step) {
    if (host.state.sub_step == 0u) {
        if (step == 1u) {
            EmitScenarioSparkTri(host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y, kAdultUi.top_bar_h);
        } else if (step == kTimeskipBannerStep) {
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, kAdultUi.screen_w, kAdultUi.top_bar_h, kPsxGouraudNeutral,
                                    kPsxGouraudNeutral, kAdultUi.bright, PsxAbrMode::Additive});
        } else if (step == kTimeskipWeretigerStep) {
            (void)host.SetupPartyOrRecover(PartyPreset::AdultCore, 5u);
        } else if (step == kTimeskipMikbaStep) {
            (void)host.SetupPartyOrRecover(PartyPreset::AdultCore, 0x1Au);
        }
    }
    DispatchScenarioTable(host, kAdultTimeskipTable, step);
}

void DispatchHiddenFactory(ScenarioHost& host, u8 step) {
    if (step == 1u && host.state.sub_step == 0u) {
        EmitScenarioSparkTri(host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y, kAdultUi.glyph_sz);
    }
    DispatchScenarioTable(host, kHiddenFactoryTable, step);
}

i32 ProbeSeaAndGuild(ScenarioHost& host, u16 x, u16 y) {
    if (const i32 rect_hit = host.ProbeTriggerRects({x, y}, kSeaAndGuildRects); rect_hit >= 0) return rect_hit;
    return ProbeScenarioTable(host, kSeaAndGuildTable, x, y);
}

void DispatchSeaAndGuild(ScenarioHost& host, u8 step) {
    if (step == 1u && host.state.sub_step == 0u) {
        (void)host.SetupPartyOrRecover(PartyPreset::GarrFlashback, 0x0Eu);
    } else if (step == 2u && !HasRequiredShipParts(host)) {
        host.ShowMessage(Area::SteelGrave, 1u).FinishStep();
        return;
    } else if (step == 3u && host.state.sub_step == 0u) {
        // 1:1 softlock recovery from scena10 Scene_SetupGarrFlashback.
        if (!host.SetupPartyOrRecover(PartyPreset::GarrFlashback, 0x19u)) {
            host.state.sub_step = 5u;
            return;
        }
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kAdultUi.grayscale_owner, kAdultUi.grayscale_shade,
                                                      kAdultUi.grayscale_shade, kAdultUi.grayscale_shade, 1u);
        }
    } else if (step == 4u && host.state.sub_step == 0u) {
        if (!host.SetupPartyOrClear(PartyPreset::AdultCore)) return;
    } else if (step == 5u) {
        // Angel Tower outside requires Garr; release cleanly instead of locking when missing.
        if (!host.party_char_ids.empty() && !host.HasPartyMember(kStoryChar.garr)) {
            host.state.script_vars[0] = 0x10u;
            host.ShowMessage(kStoryArea.angel_tower_outside, 0x10u).FinishStep();
            return;
        }
    } else if (step == 7u && host.state.sub_step == 0u) {
        (void)host.SetupPartyOrRecover(PartyPreset::AdultCore, 0x0Bu);
    }
    DispatchScenarioTable(host, kSeaAndGuildTable, step);
}

void DispatchShisuVoyage(ScenarioHost& host, u8 step) {
    // Match scena11 Scene_RunVoyageAlias (#4128): deck/sea steps 11 and 14 alias boat arrival and Shisu check.
    if (step == 11u) step = 2u;
    if (step == 14u) step = 3u;
    if (step == 1u) {
        host.Flag(StoryFlag::ShisuDishServed).ShowMessage(Area::ParchShisu, 1u).FinishStep();
        return;
    }
    if (step == 3u && host.state.sub_step == 0u && host.state.area_id == Id(Area::ParchShisu) &&
        !HasAllShisuIngredients(host)) {
        // Match scena11 shisu_ingredients.c: show missing-ingredient message and exit cleanly.
        host.ShowMessage(Area::ParchShisu, 53u).FinishStep();
        return;
    }
    if (step == 3u && host.state.sub_step == 0u) {
        (void)host.SetupPartyOrRecover(PartyPreset::AdultCore, 5u);
    }
    DispatchScenarioTable(host, kShisuVoyageTable, step);
}

i32 ProbeBlackShip(ScenarioHost& host, u16 x, u16 y) {
    if (const i32 hit = ProbeScenarioTable(host, kBlackShipTable, x, y); hit >= 0) return hit;
    return host.ProbeTriggerRects({x, y}, kBlackShipRects);
}

void DispatchBlackShip(ScenarioHost& host, u8 step) {
    if (step == 1u) {
        if (host.state.sub_step == 0u) {
            host.StartSceneEffect(SceneEffectKind::GlowScan, kAdultUi.emblem_x, kAdultUi.emblem_y);
            // Match scena12 Scene_CheckBoostConsole: Momo skips straight to console step 5.
            host.state.sub_step = (host.leader_char_id == kStoryChar.momo) ? 5u : 1u;
        }
        EmitScenarioEffectQuad(host.prim_emitter,
                               {0.0f, kAdultUi.emblem_y, kAdultUi.screen_w, kAdultUi.glyph_sz, kAdultUi.bright,
                                kPsxGouraudNeutral, kAdultUi.dim, PsxAbrMode::Additive});
        ++host.state.script_vars[0];
        host.PlaySfx(Sfx::BoostPulse);
        if (host.state.script_vars[0] >= kAdultUi.boost_target_ticks) {
            host.Flag(StoryFlag::BlackShipBoostCleared).FinishStep();
        }
        return;
    }
    DispatchScenarioTable(host, kBlackShipTable, step);
}

void DispatchDragnier(ScenarioHost& host, u8 step) {
    if (step == 2u && host.state.sub_step == 0u) {
        EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, kAdultUi.screen_w, kAdultUi.emblem_y, kAdultUi.dim,
                                                   kAdultUi.dim, kAdultUi.dim, PsxAbrMode::HalfAlpha});
    }
    DispatchScenarioTable(host, kDragnierTable, step);
}

void RunMyriaChoice(ScenarioHost& host) {
    const auto choice = static_cast<MyriaEndingChoice>(host.state.script_vars[0]);
    if (choice == MyriaEndingChoice::Accept) {
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kAdultUi.grayscale_owner, kAdultUi.grayscale_shade,
                                                      kAdultUi.grayscale_shade, kAdultUi.grayscale_shade, 1u);
            EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, kAdultUi.screen_w, kAdultUi.screen_w, kAdultUi.dim,
                                                       kAdultUi.dim, kAdultUi.dim, PsxAbrMode::HalfAlpha});
        }
        host.StartSceneEffect(SceneEffectKind::GlowScan, kAdultUi.emblem_x, kAdultUi.emblem_y);
        StepPersistentSceneEffects(host.effects, host.state.script_vars[0], host.prim_emitter);
        host.PlayBgm(kAdultUi.myria_choice_bgm)
            .Flag(StoryFlag::EndingBadAccepted)
            .ShowMessage(Area::MyriaStationRoom, 2u)
            .FadeOut()
            .FinishStep();
    } else if (choice == MyriaEndingChoice::Refuse) {
        if (host.state.sub_step == 0u) {
            (void)host.SetupPartyOrRecover(PartyPreset::AdultCore, 0x2Au);
            host.StartSceneEffect(SceneEffectKind::OrbPortal, kAdultUi.emblem_x, kAdultUi.emblem_y);
            StepPersistentSceneEffects(host.effects, host.state.script_vars[0], host.prim_emitter);
            host.StartBattle(Area::MyriaFight, kStoryEncounter.myria);
            host.state.sub_step = 1u;
        } else if (!host.state.battle_busy) {
            host.Flag(StoryFlag::MyriaFinalDefeated).EnterStep(kMyriaCollapseStep);
        }
    } else if (!host.state.message_busy) {
        // Release undecided/invalid choice states cleanly instead of hanging in Myria's room.
        host.FinishStep();
    }
}

void RunMyriaTableStep(ScenarioHost& host) {
    DispatchScenarioTable(host, kMyriaStationTable, host.state.step);
}

void RunMyriaVisions(ScenarioHost& host) {
    if (host.state.sub_step == 0u) {
        host.StartSceneEffect(SceneEffectKind::BandOrbit, kAdultUi.emblem_x, kAdultUi.emblem_y);
        StepPersistentSceneEffects(host.effects, host.state.script_vars[0], host.prim_emitter);
        // 1:1 HOOK_SCENE_SETUP_PARTY_FALLBACK_VAR0(r, 0xE) recovery from scena15 scene_frame.c.
        const bool setup_failed = host.party_setup_failed;
        for (u32 preset = 5u; preset < 9u; ++preset) {
            host.SetParty(preset);
            if (!setup_failed) break;
        }
        if (setup_failed) {
            host.party_setup_failed = false;
            host.state.script_vars[0] = 0x0Eu;
        }
        host.state.sub_step = 1u;
        return;
    }
    host.FinishStep();
}

void RunMyriaRoomTalk(ScenarioHost& host) {
    if (!host.SetupPartyOrClear(PartyPreset::AdultCore)) return;
    DispatchScenarioTable(host, kMyriaStationTable, host.state.step);
}

void RunMyriaCollapse(ScenarioHost& host) {
    if (host.state.battle_busy) return;
    if (host.state.sub_step == 0u) {
        host.StartSceneEffect(SceneEffectKind::BeamPillar, kAdultUi.emblem_x, kAdultUi.emblem_y);
    }
    StepPersistentSceneEffects(host.effects, host.state.script_vars[0], host.prim_emitter);
    host.ShakeCamera().PlaySfx(Sfx::CollapseShake);
    if (++host.state.sub_step >= kAdultUi.collapse_pulses) {
        host.Flag(StoryFlag::MyriaEscapeComplete)
            .FadeOut()
            .WarpTo(kLocations.end_game_save)
            .AdvanceTo(Chapter::EndingCredits)
            .FinishStep();
    }
}

using AdultStepFn = void (*)(ScenarioHost&);
constexpr std::array<AdultStepFn, 14u> kMyriaStepHandlers{{
    nullptr,
    RunMyriaTableStep,
    RunMyriaTableStep,
    RunMyriaChoice,
    RunMyriaCollapse,
    RunMyriaTableStep,
    RunMyriaTableStep,
    RunMyriaTableStep,
    RunMyriaVisions,
    RunMyriaRoomTalk,
    RunMyriaRoomTalk,
    RunMyriaRoomTalk,
    RunMyriaRoomTalk,
    RunMyriaRoomTalk,
}};

void DispatchMyriaStation(ScenarioHost& host, u8 step) {
    (void)DispatchByteFrom(kMyriaStepHandlers, 0u, step, host);
}

void InitAdultTransition(ScenarioHost& host) {
    InitScenarioTable(host, kAdultTransitionTable);
    if (host.prim_emitter != nullptr) {
        (void)host.prim_emitter->AllocPaletteFade(kAdultUi.palette_restore_owner, 0, 0, 0, 0u);
    }
}

i32 ProbeAdultTransition(ScenarioHost& host, u16 x, u16 y) {
    if (Cell{x, y} != kLocations.dauna_mine_entrance.cell) return -1;
    host.EnterStep(1u);
    return 0;
}

void DispatchAdultTransition(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if (host.prim_emitter != nullptr) host.prim_emitter->FreePaletteFadeByOwner(kAdultUi.palette_restore_owner);
    host.FadeIn().WarpTo(kLocations.dauna_mine_entrance).FinishStep();
}

void InitEndingCredits(ScenarioHost& host) {
    InitScenarioTable(host, kEndingCreditsTable);
    host.EnterStep(1u);
    host.state.timer = kAdultUi.flyover_ticks;
    host.state.script_vars[0] = kAdultUi.default_credit_lines;
    host.WarpTo(kLocations.end_game_save);
}

void RunCreditsFlyover(ScenarioHost& host) {
    auto& st = host.state;
    EmitScenarioEffectQuad(host.prim_emitter,
                           {0.0f, 0.0f, kAdultUi.screen_w, kAdultUi.top_bar_h, 0u, 0u, 0u, PsxAbrMode::HalfAlpha});
    if (st.timer > 0u) {
        --st.timer;
        return;
    }
    host.PlayBgm(kAdultUi.ending_credits_bgm).Flag(StoryFlag::EndingGoodComplete).EnterStep(2u);
}

void RunCreditsRoll(ScenarioHost& host) {
    auto& st = host.state;
    if (host.prim_emitter != nullptr) {
        host.prim_emitter->EmitSprt({kAdultUi.credits_x, static_cast<f32>(st.sub_step) * kAdultUi.glyph_sz, 0.0f},
                                    {kAdultUi.glyph_sz, kAdultUi.glyph_sz}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                    kAdultUi.credits_font_tex, kAdultUi.ot_z_front, kAdultUi.layer_ui);
    }
    if (++st.sub_step >= st.script_vars[0]) host.Flag(StoryFlag::CreditsRollComplete).EnterStep(kCreditsEmblemStep);
}

void RunCreditsEmblem(ScenarioHost& host) {
    if (host.prim_emitter != nullptr) {
        host.prim_emitter->EmitSprt({kAdultUi.emblem_x, kAdultUi.emblem_y, 0.0f},
                                    {kAdultUi.emblem_sz, kAdultUi.emblem_sz}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                    kAdultUi.ending_emblem_tex, kAdultUi.ot_z_front, kAdultUi.layer_ui);
    }
    host.Flag(StoryFlag::ClearSaveComplete);
    for (u32 f = kClearSave.reset_flag_first; f < kClearSave.reset_flag_end; ++f) host.SetFlag(f, false);
    host.PlayBgm(Bgm::ClearSave).WarpTo(kClearSave.spawn).EnterStep(kCreditsFinishStep);
}

void RunCreditsFinish(ScenarioHost& host) {
    host.AdvanceTo(Chapter::NewGamePlus).FinishStep();
}

constexpr std::array<AdultStepFn, 5u> kEndingCreditsHandlers{{
    nullptr,
    RunCreditsFlyover,
    RunCreditsRoll,
    RunCreditsEmblem,
    RunCreditsFinish,
}};

void DispatchEndingCredits(ScenarioHost& host, u8 step) {
    (void)DispatchByteFrom(kEndingCreditsHandlers, 0u, step, host);
}

void DispatchPostGameRematch(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if (host.state.sub_step == 0u) host.SetParty(PartyPreset::AdultCore);
    host.RunBattleStep(Area::MyriaFight, kStoryEncounter.myria, StoryFlag::MyriaFinalDefeated);
}

i32 ProbeNewGamePlus(ScenarioHost& host, u16 x, u16 y) {
    return ProbeScenarioTable(host, kNewGamePlusTable, x, y) >= 0 ? kNewGamePlusProbeCode : -1;
}

void DispatchNewGamePlus(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if ((host.state.pressed_mask & kAdultUi.pad_r1_mask) != 0u) host.PlaySfx(kAdultUi.debug_spawn_sfx);
    DispatchScenarioTable(host, kNewGamePlusTable, step);
}

} // namespace

ScenarioProgram MakeAdultTimeskipChapter() {
    return AdultChapterBind<kAdultTimeskipTable, DispatchAdultTimeskip>::Make("scena08");
}
ScenarioProgram MakeHiddenFactoryChapter() {
    return AdultChapterBind<kHiddenFactoryTable, DispatchHiddenFactory>::Make("scena09");
}
ScenarioProgram MakeSeaAndGuildChapter() {
    return AdultChapterBind<kSeaAndGuildTable, DispatchSeaAndGuild, nullptr, ProbeSeaAndGuild>::Make("scena10");
}
ScenarioProgram MakeShisuVoyageChapter() {
    return AdultChapterBind<kShisuVoyageTable, DispatchShisuVoyage>::Make("scena11");
}
ScenarioProgram MakeBlackShipChapter() {
    return AdultChapterBind<kBlackShipTable, DispatchBlackShip, nullptr, ProbeBlackShip>::Make("scena12");
}
ScenarioProgram MakeDragnierChapter() {
    return AdultChapterBind<kDragnierTable, DispatchDragnier>::Make("scena13");
}
ScenarioProgram MakeDesertCaerXhanChapter() {
    return AdultChapterBind<kDesertCaerXhanTable>::Make("scena14");
}
ScenarioProgram MakeMyriaStationChapter() {
    return AdultChapterBind<kMyriaStationTable, DispatchMyriaStation>::Make("scena15");
}
ScenarioProgram MakeAdultTransitionChapter() {
    return AdultChapterBind<kAdultTransitionTable, DispatchAdultTransition, InitAdultTransition,
                            ProbeAdultTransition>::Make("scena16");
}
ScenarioProgram MakeEndingCreditsChapter() {
    return AdultChapterBind<kEndingCreditsTable, DispatchEndingCredits, InitEndingCredits>::Make("scena17");
}
ScenarioProgram MakePostGameRematchChapter() {
    return AdultChapterBind<kPostGameRematchTable, DispatchPostGameRematch>::Make("scena18");
}
ScenarioProgram MakeNewGamePlusChapter() {
    return AdultChapterBind<kNewGamePlusTable, DispatchNewGamePlus, nullptr, ProbeNewGamePlus>::Make("scena19");
}

void RegisterAdultScenarios(ProgramRegistry<ScenarioProgram>& registry) {
    const std::array<ScenarioProgram, kAdultScenarioCount> programs{{
        MakeAdultTimeskipChapter(),
        MakeHiddenFactoryChapter(),
        MakeSeaAndGuildChapter(),
        MakeShisuVoyageChapter(),
        MakeBlackShipChapter(),
        MakeDragnierChapter(),
        MakeDesertCaerXhanChapter(),
        MakeMyriaStationChapter(),
        MakeAdultTransitionChapter(),
        MakeEndingCreditsChapter(),
        MakePostGameRematchChapter(),
        MakeNewGamePlusChapter(),
    }};
    for (const auto& prog : programs) registry.Register(prog.scenario_id, prog.name, prog);
}

} // namespace bof3::story
