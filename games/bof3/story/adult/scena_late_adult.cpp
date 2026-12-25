#include "scena_adult_internal.hpp"

#include <array>

namespace bof3::overlays {
namespace {

constexpr u32 kAreaDaunaMineEntrance = 23u;
constexpr u32 kAreaCaerXhanLift = 148u;
constexpr u32 kAreaCaerXhanLiftRide = 149u;
constexpr u32 kAreaOasis = 150u;
constexpr u32 kAreaMyriaWorkers = 167u;
constexpr u32 kAreaEdenTeepo = 172u;
constexpr u32 kAreaMyriaAfterSamples = 173u;
constexpr u32 kAreaMyriaRoom = 174u;
constexpr u32 kAreaDesertMap = 189u;
constexpr u32 kAreaDesertManmo = 196u;
constexpr u32 kAreaMyriaChimera = 197u;
constexpr u32 kAreaMyriaFight = 198u;
constexpr u32 kAreaEndGameSave = 199u;

constexpr u16 kScena14OasisX = 24u;
constexpr u16 kScena14OasisY = 23u;
constexpr u16 kScena14ManmoX = 22u;
constexpr u16 kScena14ManmoY = 16u;
constexpr u16 kScena14LiftX = 18u;
constexpr u16 kScena14LiftY = 12u;
constexpr u16 kScena15ChimeraX = 20u;
constexpr u16 kScena15ChimeraY = 18u;
constexpr u16 kScena15TeepoX = 24u;
constexpr u16 kScena15TeepoY = 14u;
constexpr u16 kScena15MyriaX = 49u;
constexpr u16 kScena15MyriaY = 40u;
constexpr u16 kScena16SetupX = 10u;
constexpr u16 kScena16SetupY = 10u;
constexpr u16 kScena17SaveX = 182u;
constexpr u16 kScena17SaveY = 18u;
constexpr u16 kScena18RematchX = 49u;
constexpr u16 kScena18RematchY = 40u;
constexpr u16 kScena19NgPlusX = 15u;
constexpr u16 kScena19NgPlusY = 33u;

constexpr u32 kBgmDesert = 0x4Cu;
constexpr u32 kBgmMyriaStation = 0x52u;
constexpr u32 kBgmTitleSetup = 0x01u;
constexpr u32 kSeCollapseShake = 0x24u;
constexpr u32 kEncounterManmo = 0x34u;
constexpr u32 kEncounterChimera = 0x38u;
constexpr u32 kEncounterTeepoDragonLord = 0x3Cu;
constexpr u32 kEncounterMyriaFinal = 0x3Fu;

constexpr u64 kCreditsFontTextureId = 0x43524544u;
constexpr u64 kEndingEmblemTextureId = 0x454D424Cu;
constexpr u64 kGrayscaleFadeOwnerId = 0x53433135u;
constexpr u64 kPaletteRestoreOwnerId = 0x53433136u;
constexpr i32 kGrayscaleShade = 96;
constexpr u16 kEndingFlyoverTicks = 4u;
constexpr u16 kEndingDefaultCreditLines = 32u;
constexpr u8 kCollapsePulseCount = 3u;
constexpr u32 kPadR1Mask = 0x0800u;
constexpr u32 kDebugActorSpawnType = 0x2Fu;
constexpr i32 kProbeIndexThird = 3;

// --- SCENA14: Oasis, Desert of Death, Manmo, Caer Xhan Lift ---
void Scena14Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdDesertCaerXhan, kBgmDesert, detail::kPartyPresetAdultCore);
}

void Scena14Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        detail::EmitWarp(host, kAreaDesertMap, kScena14OasisX, kScena14OasisY);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        detail::StepBattleFlag(host, kAreaDesertManmo, kEncounterManmo, kFlagDesertCrossed);
    } else if (step == detail::kStepThree) {
        host.SetFlag(kFlagCaerXhanLiftCleared, true);
        detail::EmitWarp(host, kAreaMyriaWorkers, kScena15ChimeraX, kScena15ChimeraY);
        detail::EmitAdvance(host, kScenarioIdMyriaStation);
        st.script_active = false;
        st.step = 0u;
    }
}

i32 Scena14Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaOasis && x == kScena14OasisX && y == kScena14OasisY) {
        detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaDesertMap || host.state.area_id == kAreaDesertManmo) &&
        !host.TestFlag(kFlagDesertCrossed) && x == kScena14ManmoX && y == kScena14ManmoY) {
        detail::ActivateStep(host.state, 2u);
        return 1;
    }
    if ((host.state.area_id == kAreaCaerXhanLift || host.state.area_id == kAreaCaerXhanLiftRide) &&
        !host.TestFlag(kFlagCaerXhanLiftCleared) && x == kScena14LiftX && y == kScena14LiftY) {
        detail::ActivateStep(host.state, detail::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA15: Myria Station, Chimera, Teepo, Myria Choice ---
void Scena15Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdMyriaStation, kBgmMyriaStation, detail::kPartyPresetAdultCore);
}

void RunScena15MyriaChoice(ScenarioHost& host) {
    auto& st = host.state;
    const auto choice = static_cast<MyriaEndingChoice>(st.script_vars[0]);
    if (choice == MyriaEndingChoice::Accept) {
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kGrayscaleFadeOwnerId, kGrayscaleShade, kGrayscaleShade,
                                                      kGrayscaleShade, 1u);
            detail::EmitAdultEffectQuad(host.prim_emitter,
                                        {0.0f, 0.0f, detail::kScreenWidthPx, detail::kScreenWidthPx, detail::kDimColor,
                                         detail::kDimColor, detail::kDimColor, PsxAbrMode::HalfAlpha});
        }
        host.SetFlag(kFlagEndingBadAccepted, true);
        detail::EmitMsg(host, kAreaMyriaRoom, 2u);
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
        detail::FinishStep(st);
        return;
    }
    if (choice == MyriaEndingChoice::Refuse) {
        if (st.sub_step == 0u) {
            detail::EmitBattle(host, kAreaMyriaFight, kEncounterMyriaFinal);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMyriaFinalDefeated, true);
            st.step = detail::kStepFour;
            st.sub_step = 0u;
        }
    }
}

void Scena15Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        detail::StepBattleFlag(host, kAreaMyriaChimera, kEncounterChimera, kFlagMyriaChimeraDefeated);
        break;
    case 2u:
        detail::StepBattleFlag(host, kAreaEdenTeepo, kEncounterTeepoDragonLord, kFlagMyriaTeepoDefeated);
        break;
    case detail::kStepThree:
        RunScena15MyriaChoice(host);
        break;
    case detail::kStepFour:
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeCollapseShake});
        ++st.sub_step;
        if (st.sub_step >= kCollapsePulseCount) {
            host.SetFlag(kFlagMyriaEscapeComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
            detail::EmitWarp(host, kAreaEndGameSave, kScena17SaveX, kScena17SaveY);
            detail::EmitAdvance(host, kScenarioIdEndingCredits);
            detail::FinishStep(st);
        }
        break;
    default:
        break;
    }
}

i32 Scena15Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaChimera && !host.TestFlag(kFlagMyriaChimeraDefeated) && x == kScena15ChimeraX &&
        y == kScena15ChimeraY) {
        detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaEdenTeepo || host.state.area_id == kAreaMyriaAfterSamples) &&
        !host.TestFlag(kFlagMyriaTeepoDefeated) && x == kScena15TeepoX && y == kScena15TeepoY) {
        detail::ActivateStep(host.state, 2u);
        return 1;
    }
    if (host.state.area_id == kAreaMyriaRoom && !host.TestFlag(kFlagMyriaEscapeComplete) && x == kScena15MyriaX &&
        y == kScena15MyriaY) {
        detail::ActivateStep(host.state, detail::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA16: Adult Transition / Palette Restore & Mine/Title Re-entry Setup ---
void Scena16Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdAdultTransition, kBgmTitleSetup,
                                  detail::kPartyPresetYoungRyuTeepoRei);
    if (host.prim_emitter != nullptr) {
        (void)host.prim_emitter->AllocPaletteFade(kPaletteRestoreOwnerId, 0, 0, 0, 0u);
    }
}

void Scena16Dispatch(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if (host.prim_emitter != nullptr) host.prim_emitter->FreePaletteFadeByOwner(kPaletteRestoreOwnerId);
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeIn});
    detail::EmitWarp(host, kAreaDaunaMineEntrance, kScena16SetupX, kScena16SetupY);
    host.state.script_active = false;
    host.state.step = 0u;
}

i32 Scena16Probe(ScenarioHost& host, u16 x, u16 y) {
    if (x == kScena16SetupX && y == kScena16SetupY) {
        detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA17: Good Ending Flyover, Staff Roll Credits, Clear Save ---
void Scena17Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdEndingCredits, kEndingBgmId, detail::kPartyPresetAdultCore);
    host.state.step = 1u;
    host.state.timer = kEndingFlyoverTicks;
    host.state.script_vars[0] = static_cast<u8>(kEndingDefaultCreditLines);
    host.state.script_active = true;
    detail::EmitWarp(host, kAreaEndGameSave, kScena17SaveX, kScena17SaveY);
}

void Scena17Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        detail::EmitAdultEffectQuad(host.prim_emitter, {0.0f, 0.0f, detail::kScreenWidthPx, detail::kTopBarHeightPx, 0u,
                                                        0u, 0u, PsxAbrMode::HalfAlpha});
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        host.SetFlag(kFlagEndingGoodComplete, true);
        st.step = 2u;
        st.sub_step = 0u;
        break;
    case 2u:
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt(
                {detail::kCreditsOriginX, static_cast<f32>(st.sub_step) * detail::kCreditsGlyphSize, 0.0f},
                {detail::kCreditsGlyphSize, detail::kCreditsGlyphSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                kCreditsFontTextureId, detail::kEffectOtZFront, detail::kEffectLayerUi);
        }
        if (++st.sub_step >= st.script_vars[0]) {
            host.SetFlag(kFlagCreditsRollComplete, true);
            st.step = detail::kStepThree;
            st.sub_step = 0u;
        }
        break;
    case detail::kStepThree:
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt({detail::kEmblemPosX, detail::kEmblemPosY, 0.0f},
                                        {detail::kEmblemSize, detail::kEmblemSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                        kEndingEmblemTextureId, detail::kEffectOtZFront, detail::kEffectLayerUi);
        }
        host.SetFlag(kFlagClearSaveComplete, true);
        for (u32 f = kClearSaveResetFlagFirst; f < kClearSaveResetFlagEnd; ++f) host.SetFlag(f, false);
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kClearSaveBgmId});
        detail::EmitWarp(host, kClearSaveSpawnArea, kClearSaveSpawnX, kClearSaveSpawnY);
        st.step = detail::kStepFour;
        break;
    case detail::kStepFour:
        detail::EmitAdvance(host, kScenarioIdNewGamePlus);
        detail::FinishStep(st);
        break;
    default:
        break;
    }
}

i32 Scena17Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaEndGameSave && x == kScena17SaveX && y == kScena17SaveY) {
        detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA18: Post-Game Mode & Rematch Dispatch ---
void Scena18Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdPostGameRematch, kClearSaveBgmId,
                                  detail::kPartyPresetYoungRyuTeepoRei);
}

void Scena18Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = detail::kPartyPresetAdultCore});
        detail::EmitBattle(host, kAreaMyriaFight, kEncounterMyriaFinal);
        st.step = 2u;
    } else if (step == 2u && !st.battle_busy) {
        host.SetFlag(kFlagMyriaFinalDefeated, true);
        st.script_active = false;
        st.step = 0u;
    }
}

i32 Scena18Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaRoom && x == kScena18RematchX && y == kScena18RematchY) {
        detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA19: NewGame+ Launch & Retail PADR1 Actor Spawn Dispatch ---
void Scena19Init(ScenarioHost& host) {
    detail::InitAdultScenarioBase(host, kScenarioIdNewGamePlus, kClearSaveBgmId, detail::kPartyPresetYoungRyuTeepoRei);
}

void Scena19Dispatch(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if ((host.state.pressed_mask & kPadR1Mask) != 0u) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kDebugActorSpawnType});
    }
    host.SetFlag(kFlagNewGamePlusArmed, true);
    detail::EmitWarp(host, kAreaDaunaMineEntrance, kScena16SetupX, kScena16SetupY);
    detail::EmitAdvance(host, kScenarioIdDaunaMine);
    host.state.script_active = false;
    host.state.step = 0u;
}

i32 Scena19Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kClearSaveSpawnArea && x == kScena19NgPlusX && y == kScena19NgPlusY) {
        detail::ActivateStep(host.state, 1u);
        return kProbeIndexThird;
    }
    return -1;
}

} // namespace

bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter) {
    if (credits.finished) return true;
    ++credits.frames_elapsed;
    if (emitter != nullptr) {
        for (u32 row = 0u; row < kCreditsVisibleRows; ++row) {
            if (credits.line_index + row < credits.total_lines) {
                const f32 y = static_cast<f32>(row * kCreditsLineHeightPx) - static_cast<f32>(credits.scroll_px);
                emitter->EmitSprt({detail::kCreditsOriginX, y, 0.0f},
                                  {detail::kCreditsGlyphSize, detail::kCreditsGlyphSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                  kCreditsFontTextureId, detail::kEffectOtZFront, detail::kEffectLayerUi);
            }
        }
    }
    if (credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    if (++credits.scroll_px >= kCreditsLineHeightPx) {
        credits.scroll_px = 0u;
        if (++credits.line_index >= credits.total_lines) {
            credits.finished = true;
            return true;
        }
    }
    return false;
}

NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover) {
    NewGamePlusResult result{};
    result.start_scenario_id = kScenarioIdDaunaMine;
    result.start_area_id = kAreaDaunaMineEntrance;
    result.clear_count = carryover.clear_count + 1u;
    result.zenny = carryover.carry_zenny ? carryover.zenny : 0u;
    result.unlocked_gene_mask = carryover.carry_genes ? carryover.unlocked_gene_mask : 0u;
    result.unlocked_master_mask = carryover.carry_masters ? carryover.unlocked_master_mask : 0u;
    result.clear_flag_set = true;

    host.SetFlag(kFlagClearSaveComplete, true);
    host.SetFlag(kFlagNewGamePlusArmed, true);

    constexpr std::array<u32, detail::kStepFive + detail::kStepMax> kStoryResetFlags{{
        kFlagAdultZombieDragonCleared,
        kFlagAdultReiReunited,
        kFlagAdultGarrTempleCleared,
        kFlagHiddenFactoryCleared,
        kFlagGaistDefeated,
        kFlagShisuDishServed,
        kFlagAmmoniteDefeated,
        kFlagDesertCrossed,
        kFlagMyriaFinalDefeated,
    }};
    for (u32 f = kClearSaveResetFlagFirst; f < kClearSaveResetFlagEnd; ++f) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    for (const u32 f : kStoryResetFlags) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    detail::EmitWarp(host, result.start_area_id, kScena16SetupX, kScena16SetupY);
    detail::EmitAdvance(host, result.start_scenario_id);
    return result;
}

ScenarioProgram MakeScena14Program() noexcept {
    return {kScenarioIdDesertCaerXhan,           "scena14",    Scena14Init,
            detail::AdultFrame<Scena14Dispatch>, Scena14Probe, Scena14Dispatch};
}
ScenarioProgram MakeScena15Program() noexcept {
    return {kScenarioIdMyriaStation, "scena15", Scena15Init, detail::AdultFrame<Scena15Dispatch>, Scena15Probe,
            Scena15Dispatch};
}
ScenarioProgram MakeScena16Program() noexcept {
    return {kScenarioIdAdultTransition,          "scena16",    Scena16Init,
            detail::AdultFrame<Scena16Dispatch>, Scena16Probe, Scena16Dispatch};
}
ScenarioProgram MakeScena17Program() noexcept {
    return {kScenarioIdEndingCredits, "scena17", Scena17Init, detail::AdultFrame<Scena17Dispatch>, Scena17Probe,
            Scena17Dispatch};
}
ScenarioProgram MakeScena18Program() noexcept {
    return {kScenarioIdPostGameRematch,          "scena18",    Scena18Init,
            detail::AdultFrame<Scena18Dispatch>, Scena18Probe, Scena18Dispatch};
}
ScenarioProgram MakeScena19Program() noexcept {
    return {kScenarioIdNewGamePlus, "scena19",      Scena19Init, detail::AdultFrame<Scena19Dispatch>,
            Scena19Probe,           Scena19Dispatch};
}

void RegisterAdultScenarios(ProgramRegistry<ScenarioProgram>& registry) {
    const std::array<ScenarioProgram, kAdultScenarioCount> programs{{
        MakeScena08Program(),
        MakeScena09Program(),
        MakeScena10Program(),
        MakeScena11Program(),
        MakeScena12Program(),
        MakeScena13Program(),
        MakeScena14Program(),
        MakeScena15Program(),
        MakeScena16Program(),
        MakeScena17Program(),
        MakeScena18Program(),
        MakeScena19Program(),
    }};
    for (const auto& prog : programs) registry.Register(prog.scenario_id, prog.name, prog);
}

} // namespace bof3::overlays
