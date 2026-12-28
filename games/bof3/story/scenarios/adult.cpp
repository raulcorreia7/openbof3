// [bof3:story.adult] Adult chapters: Timeskip -> Myria Station, Ending Credits, and NG+ (SCENA08..SCENA19).
// Source: bof3-decomp src/overlays/scenario/scena08/00/ .. scena19/00/
#include <bof3/story/scenarios/scenario.hpp>

#include <array>

namespace bof3::story {
namespace {

struct AdultUiConfig {
    i32 ot_z_front = 12;
    u32 layer_ui = 4u;
    f32 screen_width_px = 320.0f;
    f32 top_bar_height_px = 24.0f;
    f32 credits_origin_x = 16.0f;
    f32 credits_glyph_size = 16.0f;
    f32 emblem_size = 64.0f;
    f32 emblem_x = 128.0f;
    f32 emblem_y = 88.0f;
    u8 dim_color = 0x40u;
    u8 bright_color = 0xE0u;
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
};
constexpr AdultUiConfig kAdultUi{};

template <void (*Dispatch)(ScenarioHost&, u8)> void TickChapter(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Dispatch(host, host.state.step);
}

// --- SCENA08: Adult Timeskip, Dauna Mine Zombie Dragon, Ogre Road, Garr's Temple ---
enum class TimeskipStep : u8 {
    ZombieDragon = 1u,
    ReiReunion = 2u,
    GarrTemple = 3u,
};

void InitAdultTimeskip(ScenarioHost& host) {
    InitChapter(host, Chapter::AdultTimeskip, Bgm::AdultMine, PartyPreset::AdultCore);
}

void DispatchAdultTimeskip(ScenarioHost& host, u8 step) {
    switch (static_cast<TimeskipStep>(step)) {
    case TimeskipStep::ZombieDragon:
        if (host.state.sub_step == 0u) {
            EmitScenarioSparkTri(host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y, kAdultUi.top_bar_height_px);
        }
        host.RunBattleStep(Area::DaunaMineAdult, Encounter::ZombieDragon, StoryFlag::AdultZombieDragonCleared);
        break;
    case TimeskipStep::ReiReunion:
        host.RunMessageStep(Area::OgreRoad, 1u, StoryFlag::AdultReiReunited);
        break;
    case TimeskipStep::GarrTemple:
        if (host.state.sub_step == 0u) {
            EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, kAdultUi.screen_width_px, kAdultUi.top_bar_height_px,
                                                       kPsxGouraudNeutral, kPsxGouraudNeutral, kAdultUi.bright_color,
                                                       PsxAbrMode::Additive});
            host.Flag(StoryFlag::AdultGarrTempleCleared).AdvanceTo(Chapter::HiddenFactory).FinishStep();
        }
        break;
    }
}

constexpr auto kAdultTimeskipTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::McNeilFarm,
     .alt_area = Area::DaunaMineAdult,
     .cell = {51u, 39u},
     .unless_flag = StoryFlag::AdultZombieDragonCleared,
     .step = Id(TimeskipStep::ZombieDragon),
     .result = 0},
    {.area = Area::OgreRoad,
     .cell = {47u, 31u},
     .unless_flag = StoryFlag::AdultReiReunited,
     .step = Id(TimeskipStep::ReiReunion),
     .result = 1},
    {.area = Area::GarrTemple,
     .cell = {28u, 3u},
     .unless_flag = StoryFlag::AdultGarrTempleCleared,
     .step = Id(TimeskipStep::GarrTemple),
     .result = 2},
});

i32 ProbeAdultTimeskip(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kAdultTimeskipTriggers);
}

// --- SCENA09: Hidden Factory, Huge Slug, Yggdrasil ---
enum class FactoryStep : u8 {
    HugeSlug = 1u,
    YggdrasilCommune = 2u,
};

void InitHiddenFactory(ScenarioHost& host) {
    InitChapter(host, Chapter::HiddenFactory, Bgm::Factory, PartyPreset::AdultCore);
}

void DispatchHiddenFactory(ScenarioHost& host, u8 step) {
    switch (static_cast<FactoryStep>(step)) {
    case FactoryStep::HugeSlug:
        if (host.state.sub_step == 0u) {
            EmitScenarioSparkTri(host.prim_emitter, kAdultUi.emblem_x, kAdultUi.emblem_y, kAdultUi.credits_glyph_size);
        }
        host.RunBattleStep(Area::HiddenFactorySlug, Encounter::HugeSlug, StoryFlag::HiddenFactoryCleared);
        break;
    case FactoryStep::YggdrasilCommune:
        host.Flag(StoryFlag::YggdrasilCommuneDone).AdvanceTo(Chapter::SeaAndGuild).FinishStep();
        break;
    }
}

constexpr auto kHiddenFactoryTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::HiddenFactorySlug,
     .cell = {18u, 14u},
     .unless_flag = StoryFlag::HiddenFactoryCleared,
     .step = Id(FactoryStep::HugeSlug),
     .result = 0},
    {.area = Area::YggdrasilWyndia,
     .cell = {24u, 16u},
     .unless_flag = StoryFlag::YggdrasilCommuneDone,
     .step = Id(FactoryStep::YggdrasilCommune),
     .result = 1},
});

i32 ProbeHiddenFactory(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kHiddenFactoryTriggers);
}

// --- SCENA10: Cliff Gaist, Ship Parts, Machine Guild Dock ---
enum class GuildStep : u8 {
    CliffGaist = 1u,
    ShipPartsBoard = 2u,
};

void InitSeaAndGuild(ScenarioHost& host) {
    InitChapter(host, Chapter::SeaAndGuild, Bgm::GuildDock, PartyPreset::GarrFlashback);
}

void DispatchSeaAndGuild(ScenarioHost& host, u8 step) {
    switch (static_cast<GuildStep>(step)) {
    case GuildStep::CliffGaist:
        host.RunBattleStep(Area::CliffGaist, Encounter::Gaist, StoryFlag::GaistDefeated);
        break;
    case GuildStep::ShipPartsBoard:
        if (host.state.script_vars[0] >= kAdultUi.ship_parts_required) {
            host.Flag(StoryFlag::ShipPartsComplete)
                .ShakeCamera()
                .WarpTo(kLocations.machine_guild_dock)
                .AdvanceTo(Chapter::ShisuVoyage);
        } else {
            host.ShowMessage(Area::SteelGrave, 1u);
        }
        host.FinishStep();
        break;
    }
}

constexpr auto kSeaAndGuildTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::CliffGaist,
     .cell = {20u, 12u},
     .unless_flag = StoryFlag::GaistDefeated,
     .step = Id(GuildStep::CliffGaist),
     .result = 0},
    {.area = Area::SteelGrave,
     .alt_area = Area::MachineGuildDock,
     .cell = kLocations.machine_guild_dock.cell,
     .unless_flag = StoryFlag::ShipPartsComplete,
     .step = Id(GuildStep::ShipPartsBoard),
     .result = 1},
});

i32 ProbeSeaAndGuild(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kSeaAndGuildTriggers);
}

// --- SCENA11: Mariner Voyage, Shisu Cooking, Zig Boat ---
enum class ShisuStep : u8 {
    ServeDish = 1u,
    CrossSea = 2u,
};

void InitShisuVoyage(ScenarioHost& host) {
    InitChapter(host, Chapter::ShisuVoyage, Bgm::SeaVoyage, PartyPreset::AdultCore);
}

void DispatchShisuVoyage(ScenarioHost& host, u8 step) {
    switch (static_cast<ShisuStep>(step)) {
    case ShisuStep::ServeDish:
        host.Flag(StoryFlag::ShisuDishServed).ShowMessage(Area::ParchShisu, 1u).FinishStep();
        break;
    case ShisuStep::CrossSea:
        host.Flag(StoryFlag::ZigBoatCrossed)
            .WarpTo(kLocations.black_ship_boost)
            .AdvanceTo(Chapter::BlackShip)
            .FinishStep();
        break;
    }
}

constexpr auto kShisuVoyageTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::ParchShisu,
     .cell = {14u, 10u},
     .unless_flag = StoryFlag::ShisuDishServed,
     .step = Id(ShisuStep::ServeDish),
     .result = 0},
    {.area = Area::ZigBoat,
     .cell = {16u, 20u},
     .unless_flag = StoryFlag::ZigBoatCrossed,
     .step = Id(ShisuStep::CrossSea),
     .result = 1},
});

i32 ProbeShisuVoyage(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kShisuVoyageTriggers);
}

// --- SCENA12: Black Ship Boost Counter & Ammonite Boss ---
enum class BlackShipStep : u8 {
    BoostCounter = 1u,
    AmmoniteBoss = 2u,
};

void InitBlackShip(ScenarioHost& host) {
    InitChapter(host, Chapter::BlackShip, Bgm::BlackShip, PartyPreset::AdultCore);
}

void DispatchBlackShip(ScenarioHost& host, u8 step) {
    switch (static_cast<BlackShipStep>(step)) {
    case BlackShipStep::BoostCounter:
        EmitScenarioEffectQuad(host.prim_emitter,
                               {0.0f, kAdultUi.emblem_y, kAdultUi.screen_width_px, kAdultUi.credits_glyph_size,
                                kAdultUi.bright_color, kPsxGouraudNeutral, kAdultUi.dim_color, PsxAbrMode::Additive});
        ++host.state.script_vars[0];
        host.PlaySfx(Sfx::BoostPulse);
        if (host.state.script_vars[0] >= kAdultUi.boost_target_ticks) {
            host.Flag(StoryFlag::BlackShipBoostCleared).FinishStep();
        }
        break;
    case BlackShipStep::AmmoniteBoss:
        if (host.RunBattleStep(Area::BlackShipAmmonite, Encounter::Ammonite, StoryFlag::AmmoniteDefeated)) {
            host.AdvanceTo(Chapter::Dragnier);
        }
        break;
    }
}

constexpr auto kBlackShipTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::BlackShipBoost,
     .cell = kLocations.black_ship_boost.cell,
     .unless_flag = StoryFlag::BlackShipBoostCleared,
     .step = Id(BlackShipStep::BoostCounter),
     .result = 0},
    {.area = Area::BlackShipAmmonite,
     .cell = {26u, 18u},
     .unless_flag = StoryFlag::AmmoniteDefeated,
     .step = Id(BlackShipStep::AmmoniteBoss),
     .result = 1},
});

i32 ProbeBlackShip(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kBlackShipTriggers);
}

// --- SCENA13: Container Yard, Dragnier Surface & Elder ---
enum class DragnierStep : u8 {
    ContainerYard = 1u,
    ElderTrial = 2u,
};

void InitDragnier(ScenarioHost& host) {
    InitChapter(host, Chapter::Dragnier, Bgm::Dragnier, PartyPreset::AdultCore);
}

void DispatchDragnier(ScenarioHost& host, u8 step) {
    switch (static_cast<DragnierStep>(step)) {
    case DragnierStep::ContainerYard:
        host.Flag(StoryFlag::ContainerYardCleared).WarpTo(kLocations.dragnier_surface).FinishStep();
        break;
    case DragnierStep::ElderTrial:
        if (host.state.sub_step == 0u) {
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, kAdultUi.screen_width_px, kAdultUi.emblem_y, kAdultUi.dim_color,
                                    kAdultUi.dim_color, kAdultUi.dim_color, PsxAbrMode::HalfAlpha});
        }
        if (host.RunBattleStep(Area::DragnierElder, Encounter::Elder, StoryFlag::DragnierElderDefeated)) {
            host.AdvanceTo(Chapter::DesertCaerXhan);
        }
        break;
    }
}

constexpr auto kDragnierTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::ContainerYard,
     .cell = {30u, 16u},
     .unless_flag = StoryFlag::ContainerYardCleared,
     .step = Id(DragnierStep::ContainerYard),
     .result = 0},
    {.area = Area::DragnierSurface,
     .alt_area = Area::DragnierElder,
     .cell = kLocations.dragnier_surface.cell,
     .unless_flag = StoryFlag::DragnierElderDefeated,
     .step = Id(DragnierStep::ElderTrial),
     .result = 1},
});

i32 ProbeDragnier(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kDragnierTriggers);
}

// --- SCENA14: Oasis, Desert of Death, Manmo, Caer Xhan Lift ---
enum class DesertStep : u8 {
    EnterDesert = 1u,
    ManmoBoss = 2u,
    CaerXhanLift = 3u,
};

void InitDesertCaerXhan(ScenarioHost& host) {
    InitChapter(host, Chapter::DesertCaerXhan, Bgm::Desert, PartyPreset::AdultCore);
}

void DispatchDesertCaerXhan(ScenarioHost& host, u8 step) {
    switch (static_cast<DesertStep>(step)) {
    case DesertStep::EnterDesert:
        host.WarpTo(kLocations.desert_start).FinishStep();
        break;
    case DesertStep::ManmoBoss:
        host.RunBattleStep(Area::DesertManmo, Encounter::Manmo, StoryFlag::DesertCrossed);
        break;
    case DesertStep::CaerXhanLift:
        host.Flag(StoryFlag::CaerXhanLiftCleared)
            .WarpTo(kLocations.myria_workers)
            .AdvanceTo(Chapter::MyriaStation)
            .FinishStep();
        break;
    }
}

constexpr auto kDesertCaerXhanTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::Oasis, .cell = kLocations.desert_start.cell, .step = Id(DesertStep::EnterDesert), .result = 0},
    {.area = Area::DesertOfDeath,
     .alt_area = Area::DesertManmo,
     .cell = {22u, 16u},
     .unless_flag = StoryFlag::DesertCrossed,
     .step = Id(DesertStep::ManmoBoss),
     .result = 1},
    {.area = Area::CaerXhanLift,
     .alt_area = Area::CaerXhanLiftRide,
     .cell = {18u, 12u},
     .unless_flag = StoryFlag::CaerXhanLiftCleared,
     .step = Id(DesertStep::CaerXhanLift),
     .result = 2},
});

i32 ProbeDesertCaerXhan(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kDesertCaerXhanTriggers);
}

// --- SCENA15: Myria Station, Chimera, Teepo, Myria Choice ---
enum class MyriaStep : u8 {
    Chimera = 1u,
    Teepo = 2u,
    MyriaChoice = 3u,
    CollapseEscape = 4u,
};

void InitMyriaStation(ScenarioHost& host) {
    InitChapter(host, Chapter::MyriaStation, Bgm::MyriaStation, PartyPreset::AdultCore);
}

void RunMyriaChoice(ScenarioHost& host) {
    const auto choice = static_cast<MyriaEndingChoice>(host.state.script_vars[0]);
    if (choice == MyriaEndingChoice::Accept) {
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kAdultUi.grayscale_owner, kAdultUi.grayscale_shade,
                                                      kAdultUi.grayscale_shade, kAdultUi.grayscale_shade, 1u);
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, kAdultUi.screen_width_px, kAdultUi.screen_width_px, kAdultUi.dim_color,
                                    kAdultUi.dim_color, kAdultUi.dim_color, PsxAbrMode::HalfAlpha});
        }
        host.Flag(StoryFlag::EndingBadAccepted).ShowMessage(Area::MyriaStationRoom, 2u).FadeOut().FinishStep();
        return;
    }
    if (choice == MyriaEndingChoice::Refuse) {
        if (host.state.sub_step == 0u) {
            host.StartBattle(Area::MyriaFight, Encounter::MyriaFinal);
            host.state.sub_step = 1u;
        } else if (!host.state.battle_busy) {
            host.Flag(StoryFlag::MyriaFinalDefeated).EnterStep(MyriaStep::CollapseEscape);
        }
    }
}

void DispatchMyriaStation(ScenarioHost& host, u8 step) {
    switch (static_cast<MyriaStep>(step)) {
    case MyriaStep::Chimera:
        host.RunBattleStep(Area::MyriaChimera, Encounter::Chimera, StoryFlag::MyriaChimeraDefeated);
        break;
    case MyriaStep::Teepo:
        host.RunBattleStep(Area::EdenTeepo, Encounter::TeepoDragonLord, StoryFlag::MyriaTeepoDefeated);
        break;
    case MyriaStep::MyriaChoice:
        RunMyriaChoice(host);
        break;
    case MyriaStep::CollapseEscape:
        host.ShakeCamera().PlaySfx(Sfx::CollapseShake);
        if (++host.state.sub_step >= kAdultUi.collapse_pulses) {
            host.Flag(StoryFlag::MyriaEscapeComplete)
                .FadeOut()
                .WarpTo(kLocations.end_game_save)
                .AdvanceTo(Chapter::EndingCredits)
                .FinishStep();
        }
        break;
    }
}

constexpr auto kMyriaStationTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::MyriaChimera,
     .cell = kLocations.myria_workers.cell,
     .unless_flag = StoryFlag::MyriaChimeraDefeated,
     .step = Id(MyriaStep::Chimera),
     .result = 0},
    {.area = Area::EdenTeepo,
     .alt_area = Area::MyriaAfterSamples,
     .cell = {24u, 14u},
     .unless_flag = StoryFlag::MyriaTeepoDefeated,
     .step = Id(MyriaStep::Teepo),
     .result = 1},
    {.area = Area::MyriaStationRoom,
     .cell = {49u, 40u},
     .unless_flag = StoryFlag::MyriaEscapeComplete,
     .step = Id(MyriaStep::MyriaChoice),
     .result = 2},
});

i32 ProbeMyriaStation(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kMyriaStationTriggers);
}

// --- SCENA16: Adult Transition / Palette Restore & Mine Re-entry Setup ---
enum class TransitionStep : u8 {
    RestoreAndEnter = 1u,
};

void InitAdultTransition(ScenarioHost& host) {
    InitChapter(host, Chapter::AdultTransition, Bgm::TitleSetup, PartyPreset::YoungRyuTeepoRei);
    if (host.prim_emitter != nullptr) {
        (void)host.prim_emitter->AllocPaletteFade(kAdultUi.palette_restore_owner, 0, 0, 0, 0u);
    }
}

void DispatchAdultTransition(ScenarioHost& host, u8 step) {
    if (step != Id(TransitionStep::RestoreAndEnter)) return;
    if (host.prim_emitter != nullptr) host.prim_emitter->FreePaletteFadeByOwner(kAdultUi.palette_restore_owner);
    host.FadeIn().WarpTo(kLocations.dauna_mine_entrance).FinishStep();
}

i32 ProbeAdultTransition(ScenarioHost& host, u16 x, u16 y) {
    if (Cell{x, y} == kLocations.dauna_mine_entrance.cell) {
        host.EnterStep(TransitionStep::RestoreAndEnter);
        return 0;
    }
    return -1;
}

// --- SCENA17: Good Ending Flyover, Staff Roll Credits, Clear Save ---
enum class EndingStep : u8 {
    Flyover = 1u,
    CreditsRoll = 2u,
    ClearSave = 3u,
    AdvanceToNewGamePlus = 4u,
};

void InitEndingCredits(ScenarioHost& host) {
    InitChapter(host, Chapter::EndingCredits, Bgm::Ending, PartyPreset::AdultCore);
    host.EnterStep(EndingStep::Flyover);
    host.state.timer = kAdultUi.flyover_ticks;
    host.state.script_vars[0] = kAdultUi.default_credit_lines;
    host.WarpTo(kLocations.end_game_save);
}

void DispatchEndingCredits(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (static_cast<EndingStep>(step)) {
    case EndingStep::Flyover:
        EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, kAdultUi.screen_width_px, kAdultUi.top_bar_height_px, 0u,
                                                   0u, 0u, PsxAbrMode::HalfAlpha});
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        host.Flag(StoryFlag::EndingGoodComplete).EnterStep(EndingStep::CreditsRoll);
        break;
    case EndingStep::CreditsRoll:
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt(
                {kAdultUi.credits_origin_x, static_cast<f32>(st.sub_step) * kAdultUi.credits_glyph_size, 0.0f},
                {kAdultUi.credits_glyph_size, kAdultUi.credits_glyph_size}, {0.0f, 0.0f}, {1.0f, 1.0f},
                kAdultUi.credits_font_tex, kAdultUi.ot_z_front, kAdultUi.layer_ui);
        }
        if (++st.sub_step >= st.script_vars[0]) {
            host.Flag(StoryFlag::CreditsRollComplete).EnterStep(EndingStep::ClearSave);
        }
        break;
    case EndingStep::ClearSave:
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt({kAdultUi.emblem_x, kAdultUi.emblem_y, 0.0f},
                                        {kAdultUi.emblem_size, kAdultUi.emblem_size}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                        kAdultUi.ending_emblem_tex, kAdultUi.ot_z_front, kAdultUi.layer_ui);
        }
        host.Flag(StoryFlag::ClearSaveComplete);
        for (u32 f = kClearSave.reset_flag_first; f < kClearSave.reset_flag_end; ++f) host.SetFlag(f, false);
        host.PlayBgm(Bgm::ClearSave).WarpTo(kClearSave.spawn).EnterStep(EndingStep::AdvanceToNewGamePlus);
        break;
    case EndingStep::AdvanceToNewGamePlus:
        host.AdvanceTo(Chapter::NewGamePlus).FinishStep();
        break;
    }
}

constexpr auto kEndingCreditsTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::EndGameSave, .cell = kLocations.end_game_save.cell, .step = Id(EndingStep::Flyover), .result = 0},
});

i32 ProbeEndingCredits(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kEndingCreditsTriggers);
}

// --- SCENA18: Post-Game Rematch ---
enum class RematchStep : u8 {
    StartRematch = 1u,
    WaitVictory = 2u,
};

void InitPostGameRematch(ScenarioHost& host) {
    InitChapter(host, Chapter::PostGameRematch, Bgm::ClearSave, PartyPreset::YoungRyuTeepoRei);
}

void DispatchPostGameRematch(ScenarioHost& host, u8 step) {
    switch (static_cast<RematchStep>(step)) {
    case RematchStep::StartRematch:
        host.SetParty(PartyPreset::AdultCore)
            .StartBattle(Area::MyriaFight, Encounter::MyriaFinal)
            .EnterStep(RematchStep::WaitVictory);
        break;
    case RematchStep::WaitVictory:
        if (!host.state.battle_busy) {
            host.Flag(StoryFlag::MyriaFinalDefeated).FinishStep();
        }
        break;
    }
}

constexpr auto kPostGameRematchTriggers = std::to_array<ScenarioTrigger>({
    {.area = Area::MyriaStationRoom, .cell = {49u, 40u}, .step = Id(RematchStep::StartRematch), .result = 0},
});

i32 ProbePostGameRematch(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kPostGameRematchTriggers);
}

// --- SCENA19: NewGame+ Launch & Retail PADR1 Actor Spawn ---
enum class NewGamePlusStep : u8 {
    LaunchNewGamePlus = 1u,
};

void InitNewGamePlus(ScenarioHost& host) {
    InitChapter(host, Chapter::NewGamePlus, Bgm::ClearSave, PartyPreset::YoungRyuTeepoRei);
}

void DispatchNewGamePlus(ScenarioHost& host, u8 step) {
    if (step != Id(NewGamePlusStep::LaunchNewGamePlus)) return;
    if ((host.state.pressed_mask & kAdultUi.pad_r1_mask) != 0u) {
        host.PlaySfx(kAdultUi.debug_spawn_sfx);
    }
    host.Flag(StoryFlag::NewGamePlusArmed)
        .WarpTo(kLocations.dauna_mine_entrance)
        .AdvanceTo(Chapter::DaunaMine)
        .FinishStep();
}

constexpr auto kNewGamePlusTriggers = std::to_array<ScenarioTrigger>({
    {.area = kClearSave.spawn.area,
     .cell = kClearSave.spawn.cell,
     .step = Id(NewGamePlusStep::LaunchNewGamePlus),
     .result = 3},
});

i32 ProbeNewGamePlus(ScenarioHost& host, u16 x, u16 y) {
    return host.ProbeTriggers({x, y}, kNewGamePlusTriggers);
}

[[nodiscard]] ScenarioProgram MakeCustomChapter(Chapter chapter, StrView slug, void (*on_init)(ScenarioHost&),
                                                void (*on_frame)(ScenarioHost&), i32 (*probe)(ScenarioHost&, u16, u16),
                                                void (*dispatch)(ScenarioHost&, u8)) noexcept {
    return ScenarioProgram{
        .scenario_id = Id(chapter),
        .name = slug,
        .on_init = on_init,
        .on_frame = on_frame,
        .probe_position = probe,
        .dispatch_state = dispatch,
    };
}

} // namespace

ScenarioProgram MakeAdultTimeskipChapter() noexcept {
    return MakeCustomChapter(Chapter::AdultTimeskip, "scena08", InitAdultTimeskip, TickChapter<DispatchAdultTimeskip>,
                             ProbeAdultTimeskip, DispatchAdultTimeskip);
}
ScenarioProgram MakeHiddenFactoryChapter() noexcept {
    return MakeCustomChapter(Chapter::HiddenFactory, "scena09", InitHiddenFactory, TickChapter<DispatchHiddenFactory>,
                             ProbeHiddenFactory, DispatchHiddenFactory);
}
ScenarioProgram MakeSeaAndGuildChapter() noexcept {
    return MakeCustomChapter(Chapter::SeaAndGuild, "scena10", InitSeaAndGuild, TickChapter<DispatchSeaAndGuild>,
                             ProbeSeaAndGuild, DispatchSeaAndGuild);
}
ScenarioProgram MakeShisuVoyageChapter() noexcept {
    return MakeCustomChapter(Chapter::ShisuVoyage, "scena11", InitShisuVoyage, TickChapter<DispatchShisuVoyage>,
                             ProbeShisuVoyage, DispatchShisuVoyage);
}
ScenarioProgram MakeBlackShipChapter() noexcept {
    return MakeCustomChapter(Chapter::BlackShip, "scena12", InitBlackShip, TickChapter<DispatchBlackShip>,
                             ProbeBlackShip, DispatchBlackShip);
}
ScenarioProgram MakeDragnierChapter() noexcept {
    return MakeCustomChapter(Chapter::Dragnier, "scena13", InitDragnier, TickChapter<DispatchDragnier>, ProbeDragnier,
                             DispatchDragnier);
}
ScenarioProgram MakeDesertCaerXhanChapter() noexcept {
    return MakeCustomChapter(Chapter::DesertCaerXhan, "scena14", InitDesertCaerXhan,
                             TickChapter<DispatchDesertCaerXhan>, ProbeDesertCaerXhan, DispatchDesertCaerXhan);
}
ScenarioProgram MakeMyriaStationChapter() noexcept {
    return MakeCustomChapter(Chapter::MyriaStation, "scena15", InitMyriaStation, TickChapter<DispatchMyriaStation>,
                             ProbeMyriaStation, DispatchMyriaStation);
}
ScenarioProgram MakeAdultTransitionChapter() noexcept {
    return MakeCustomChapter(Chapter::AdultTransition, "scena16", InitAdultTransition,
                             TickChapter<DispatchAdultTransition>, ProbeAdultTransition, DispatchAdultTransition);
}
ScenarioProgram MakeEndingCreditsChapter() noexcept {
    return MakeCustomChapter(Chapter::EndingCredits, "scena17", InitEndingCredits, TickChapter<DispatchEndingCredits>,
                             ProbeEndingCredits, DispatchEndingCredits);
}
ScenarioProgram MakePostGameRematchChapter() noexcept {
    return MakeCustomChapter(Chapter::PostGameRematch, "scena18", InitPostGameRematch,
                             TickChapter<DispatchPostGameRematch>, ProbePostGameRematch, DispatchPostGameRematch);
}
ScenarioProgram MakeNewGamePlusChapter() noexcept {
    return MakeCustomChapter(Chapter::NewGamePlus, "scena19", InitNewGamePlus, TickChapter<DispatchNewGamePlus>,
                             ProbeNewGamePlus, DispatchNewGamePlus);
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
