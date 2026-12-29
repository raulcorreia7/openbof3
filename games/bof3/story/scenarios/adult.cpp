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
constexpr u8 kMyriaCollapseStep = 4u;
constexpr u8 kCreditsEmblemStep = 3u;
constexpr u8 kCreditsFinishStep = 4u;
constexpr i32 kNewGamePlusProbeCode = 3;

constexpr ScenarioBeatSpec Beat(u8 step, Area area, Cell trigger, StoryFlag flag = StoryFlag::None,
                                Encounter battle = Encounter::None, Location warp = {Area::None, {}},
                                Chapter advance = Chapter::None, Area alt_area = Area::None, u32 msg_id = 0u,
                                bool shake = false, Bgm bgm_on_enter = Bgm::None, Bgm bgm_on_complete = Bgm::None,
                                u32 sfx_raw = 0u, SceneEffectKind fx_kind = SceneEffectKind::None) noexcept {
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
            0u,
            Sfx::None,
            0u,
            advance,
            shake,
            false,
            {},
            bgm_on_enter,
            bgm_on_complete,
            sfx_raw,
            static_cast<u8>(fx_kind)};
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
constexpr std::array<ScenarioBeatSpec, 3u> kAdultTimeskipBeats{{
    Beat(1u, Area::DaunaMineAdult, {51u, 39u}, StoryFlag::AdultZombieDragonCleared, Encounter::ZombieDragon, kNoWarp,
         Chapter::None, Area::McNeilFarm),
    Beat(2u, Area::OgreRoad, {47u, 31u}, StoryFlag::AdultReiReunited, Encounter::None, kNoWarp, Chapter::None,
         Area::None, 1u),
    Beat(3u, Area::GarrTemple, {28u, 3u}, StoryFlag::AdultGarrTempleCleared, Encounter::None, kNoWarp,
         Chapter::HiddenFactory),
}};
constexpr ScenarioTableSpec kAdultTimeskipTable{Chapter::AdultTimeskip, Bgm::AdultMine, PartyPreset::AdultCore,
                                                kAdultTimeskipBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kHiddenFactoryBeats{{
    Beat(1u, Area::HiddenFactorySlug, {18u, 14u}, StoryFlag::HiddenFactoryCleared, Encounter::HugeSlug, kNoWarp,
         Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.factory_bgm)),
    Beat(2u, Area::YggdrasilWyndia, {24u, 16u}, StoryFlag::YggdrasilCommuneDone, Encounter::None, kNoWarp,
         Chapter::SeaAndGuild),
}};
constexpr ScenarioTableSpec kHiddenFactoryTable{Chapter::HiddenFactory, Bgm::Factory, PartyPreset::AdultCore,
                                                kHiddenFactoryBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kSeaAndGuildBeats{{
    Beat(1u, Area::CliffGaist, {20u, 12u}, StoryFlag::GaistDefeated, Encounter::Gaist, kNoWarp, Chapter::None,
         Area::None, 0u, false, Bgm::None, Bgm::None, kAdultUi.guild_deis_sfx, SceneEffectKind::BandOrbit),
    Beat(2u, Area::SteelGrave, kLocations.machine_guild_dock.cell, StoryFlag::ShipPartsComplete, Encounter::None,
         kLocations.machine_guild_dock, Chapter::ShisuVoyage, Area::MachineGuildDock, 0u, true),
}};
constexpr ScenarioTableSpec kSeaAndGuildTable{Chapter::SeaAndGuild, Bgm::GuildDock, PartyPreset::GarrFlashback,
                                              kSeaAndGuildBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kShisuVoyageBeats{{
    Beat(1u, Area::ParchShisu, {14u, 10u}, StoryFlag::ShisuDishServed, Encounter::None, kNoWarp, Chapter::None,
         Area::None, 0u, false, Bgm::None, Bgm::None, 1u),
    Beat(2u, Area::ZigBoat, {16u, 20u}, StoryFlag::ZigBoatCrossed, Encounter::None, kLocations.black_ship_boost,
         Chapter::BlackShip),
}};
constexpr ScenarioTableSpec kShisuVoyageTable{Chapter::ShisuVoyage, Bgm::SeaVoyage, PartyPreset::AdultCore,
                                              kShisuVoyageBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kBlackShipBeats{{
    Beat(1u, Area::BlackShipBoost, kLocations.black_ship_boost.cell, StoryFlag::BlackShipBoostCleared, Encounter::None,
         kNoWarp, Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.black_ship_bgm)),
    Beat(2u, Area::BlackShipAmmonite, {26u, 18u}, StoryFlag::AmmoniteDefeated, Encounter::Ammonite, kNoWarp,
         Chapter::Dragnier, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.black_ship_boss_bgm)),
}};
constexpr ScenarioTableSpec kBlackShipTable{Chapter::BlackShip, Bgm::BlackShip, PartyPreset::AdultCore,
                                            kBlackShipBeats};

constexpr std::array<ScenarioBeatSpec, 2u> kDragnierBeats{{
    Beat(1u, Area::ContainerYard, {30u, 16u}, StoryFlag::ContainerYardCleared, Encounter::None,
         kLocations.dragnier_surface),
    Beat(2u, Area::DragnierElder, kLocations.dragnier_surface.cell, StoryFlag::DragnierElderDefeated, Encounter::Elder,
         kNoWarp, Chapter::DesertCaerXhan, Area::DragnierSurface, 0u, false,
         static_cast<Bgm>(kAdultUi.dragnier_elder_bgm)),
}};
constexpr ScenarioTableSpec kDragnierTable{Chapter::Dragnier, Bgm::Dragnier, PartyPreset::AdultCore, kDragnierBeats};

constexpr std::array<ScenarioBeatSpec, 3u> kDesertCaerXhanBeats{{
    Beat(1u, Area::Oasis, kLocations.desert_start.cell, StoryFlag::None, Encounter::None, kLocations.desert_start),
    Beat(2u, Area::DesertManmo, {22u, 16u}, StoryFlag::DesertCrossed, Encounter::Manmo, kNoWarp, Chapter::None,
         Area::DesertOfDeath),
    Beat(3u, Area::CaerXhanLift, {18u, 12u}, StoryFlag::CaerXhanLiftCleared, Encounter::None, kLocations.myria_workers,
         Chapter::MyriaStation, Area::CaerXhanLiftRide),
}};
constexpr ScenarioTableSpec kDesertCaerXhanTable{Chapter::DesertCaerXhan, Bgm::Desert, PartyPreset::AdultCore,
                                                 kDesertCaerXhanBeats};

constexpr std::array<ScenarioBeatSpec, 3u> kMyriaStationBeats{{
    Beat(1u, Area::MyriaChimera, kLocations.myria_workers.cell, StoryFlag::MyriaChimeraDefeated, Encounter::Chimera,
         kNoWarp, Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.myria_sample_bgm), Bgm::None, 0u,
         SceneEffectKind::FanPortal),
    Beat(2u, Area::EdenTeepo, {24u, 14u}, StoryFlag::MyriaTeepoDefeated, Encounter::TeepoDragonLord, kNoWarp,
         Chapter::None, Area::MyriaAfterSamples, 0u, false, static_cast<Bgm>(kAdultUi.myria_teepo_bgm), Bgm::None, 0u,
         SceneEffectKind::OrbPortal),
    Beat(3u, Area::MyriaStationRoom, {49u, 40u}, StoryFlag::MyriaEscapeComplete, Encounter::None, kNoWarp,
         Chapter::None, Area::None, 0u, false, static_cast<Bgm>(kAdultUi.myria_choice_bgm), Bgm::None, 0u,
         SceneEffectKind::GlowScan),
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
    Beat(1u, Area::MyriaStationRoom, {49u, 40u}, StoryFlag::None, Encounter::MyriaFinal),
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

void DispatchSeaAndGuild(ScenarioHost& host, u8 step) {
    if (step == 2u && host.state.script_vars[0] < kAdultUi.ship_parts_required) {
        host.ShowMessage(Area::SteelGrave, 1u).FinishStep();
        return;
    }
    DispatchScenarioTable(host, kSeaAndGuildTable, step);
}

void DispatchShisuVoyage(ScenarioHost& host, u8 step) {
    if (step == 1u) {
        host.Flag(StoryFlag::ShisuDishServed).ShowMessage(Area::ParchShisu, 1u).FinishStep();
        return;
    }
    DispatchScenarioTable(host, kShisuVoyageTable, step);
}

void DispatchBlackShip(ScenarioHost& host, u8 step) {
    if (step == 1u) {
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
            EmitSceneEffectPreview(SceneEffectKind::GlowScan, host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y,
                                   host.state.frame_count);
            EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, kAdultUi.screen_w, kAdultUi.screen_w, kAdultUi.dim,
                                                       kAdultUi.dim, kAdultUi.dim, PsxAbrMode::HalfAlpha});
        }
        host.PlayBgm(kAdultUi.myria_choice_bgm)
            .Flag(StoryFlag::EndingBadAccepted)
            .ShowMessage(Area::MyriaStationRoom, 2u)
            .FadeOut()
            .FinishStep();
    } else if (choice == MyriaEndingChoice::Refuse) {
        if (host.state.sub_step == 0u) {
            EmitSceneEffectPreview(SceneEffectKind::OrbPortal, host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y,
                                   host.state.frame_count);
            host.StartBattle(Area::MyriaFight, Encounter::MyriaFinal);
            host.state.sub_step = 1u;
        } else if (!host.state.battle_busy) {
            host.Flag(StoryFlag::MyriaFinalDefeated).EnterStep(kMyriaCollapseStep);
        }
    }
}

void RunMyriaTableStep(ScenarioHost& host) {
    DispatchScenarioTable(host, kMyriaStationTable, host.state.step);
}

void RunMyriaCollapse(ScenarioHost& host) {
    EmitSceneEffectPreview(SceneEffectKind::BeamPillar, host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y,
                           host.state.frame_count);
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
constexpr std::array<AdultStepFn, 5u> kMyriaStepHandlers{{
    nullptr,
    RunMyriaTableStep,
    RunMyriaTableStep,
    RunMyriaChoice,
    RunMyriaCollapse,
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
    host.RunBattleStep(Area::MyriaFight, Encounter::MyriaFinal, StoryFlag::MyriaFinalDefeated);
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
    return AdultChapterBind<kSeaAndGuildTable, DispatchSeaAndGuild>::Make("scena10");
}
ScenarioProgram MakeShisuVoyageChapter() {
    return AdultChapterBind<kShisuVoyageTable, DispatchShisuVoyage>::Make("scena11");
}
ScenarioProgram MakeBlackShipChapter() {
    return AdultChapterBind<kBlackShipTable, DispatchBlackShip>::Make("scena12");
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
