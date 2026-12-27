// [bof3:story.scenarios_adult] Adult scenarios (SCENA08..SCENA19).
#include <bof3/story/scenarios/scenario.hpp>

#include <array>

namespace bof3::story::adult_detail {
inline constexpr u32 kPartyPresetAdultCore = 8u;
inline constexpr u32 kPartyPresetYoungRyuTeepoRei = 1u;
inline constexpr i32 kEffectOtZFront = 12;
inline constexpr u32 kEffectLayerUi = 4u;
inline constexpr u8 kStepThree = 3u;
inline constexpr u8 kStepFour = 4u;
inline constexpr f32 kScreenWidthPx = 320.0f;
inline constexpr f32 kTopBarHeightPx = 24.0f;
inline constexpr f32 kCreditsOriginX = 16.0f;
inline constexpr f32 kCreditsGlyphSize = 16.0f;
inline constexpr f32 kEmblemSize = 64.0f;
inline constexpr f32 kEmblemPosX = 128.0f;
inline constexpr f32 kEmblemPosY = 88.0f;
inline constexpr u8 kDimColor = 0x40u;
inline constexpr u8 kBrightColor = 0xE0u;

inline void FinishStep(ScenarioState& st) noexcept {
    st.script_active = false;
    st.step = 0u;
    st.sub_step = 0u;
}
inline void ActivateStep(ScenarioState& st, u8 step) noexcept {
    st.step = step;
    st.sub_step = 0u;
    st.script_active = true;
}
inline void EmitBattle(ScenarioHost& host, u32 area_id, u32 encounter_id) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::StartBattle, .area_id = area_id, .param_a = encounter_id});
}
inline void EmitWarp(ScenarioHost& host, u32 area_id, u32 x, u32 y) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::WarpArea, .area_id = area_id, .param_a = x, .param_b = y});
}
inline void EmitAdvance(ScenarioHost& host, u32 next_scenario) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = next_scenario});
}
inline void EmitMsg(ScenarioHost& host, u32 area_id, u32 msg_id) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::RequestMessage, .area_id = area_id, .param_a = msg_id});
}
inline void StepBattleFlag(ScenarioHost& host, u32 area_id, u32 encounter_id, u32 flag_id) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        EmitBattle(host, area_id, encounter_id);
        st.sub_step = 1u;
    } else if (!st.battle_busy) {
        host.SetFlag(flag_id, true);
        FinishStep(st);
    }
}
template <void (*Dispatch)(ScenarioHost&, u8)> void AdultFrame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Dispatch(host, host.state.step);
}
} // namespace bof3::story::adult_detail

namespace bof3::story {
namespace {

constexpr u32 kAreaMcNeilFarm = 1u;
constexpr u32 kAreaOgreRoad = 12u;
constexpr u32 kAreaGarrTemple = 13u;
constexpr u32 kAreaDaunaMineAdult = 108u;
constexpr u32 kAreaHiddenFactorySlug = 119u;
constexpr u32 kAreaCliffGaist = 120u;
constexpr u32 kAreaYggdrasilWyndia = 122u;
constexpr u32 kAreaSteelGrave = 127u;
constexpr u32 kAreaMachineGuildDock = 128u;
constexpr u32 kAreaParchShisu = 130u;
constexpr u32 kAreaZigBoat = 131u;
constexpr u32 kAreaBlackShipAmmonite = 134u;
constexpr u32 kAreaBlackShipBoost = 136u;
constexpr u32 kAreaDragnierSurface = 143u;
constexpr u32 kAreaDragnierElder = 144u;
constexpr u32 kAreaContainerYard = 146u;

constexpr u16 kScena08FarmX = 51u;
constexpr u16 kScena08FarmY = 39u;
constexpr u16 kScena08OgreX = 47u;
constexpr u16 kScena08OgreY = 31u;
constexpr u16 kScena08TempleX = 28u;
constexpr u16 kScena08TempleY = 3u;
constexpr u16 kScena09FactoryX = 18u;
constexpr u16 kScena09FactoryY = 14u;
constexpr u16 kScena09YggdrasilX = 24u;
constexpr u16 kScena09YggdrasilY = 16u;
constexpr u16 kScena10GaistX = 20u;
constexpr u16 kScena10GaistY = 12u;
constexpr u16 kScena10PartsX = 32u;
constexpr u16 kScena10PartsY = 18u;
constexpr u8 kScena10PartsRequired = 5u;
constexpr u16 kScena11ShisuX = 14u;
constexpr u16 kScena11ShisuY = 10u;
constexpr u16 kScena11BoatX = 16u;
constexpr u16 kScena11BoatY = 20u;
constexpr u16 kScena12BoostX = 22u;
constexpr u16 kScena12BoostY = 12u;
constexpr u16 kScena12AmmoniteX = 26u;
constexpr u16 kScena12AmmoniteY = 18u;
constexpr u8 kBoostTargetTicks = 12u;
constexpr u16 kScena13ContainerX = 30u;
constexpr u16 kScena13ContainerY = 16u;
constexpr u16 kScena13ElderX = 15u;
constexpr u16 kScena13ElderY = 33u;

constexpr u32 kBgmAdultMine = 0x30u;
constexpr u32 kBgmFactory = 0x35u;
constexpr u32 kBgmGuildDock = 0x3Au;
constexpr u32 kBgmSeaVoyage = 0x3Eu;
constexpr u32 kBgmBlackShip = 0x42u;
constexpr u32 kBgmDragnier = 0x48u;
constexpr u32 kSeBoostPulse = 0x28u;

constexpr u32 kEncounterZombieDragon = 0x20u;
constexpr u32 kEncounterHugeSlug = 0x24u;
constexpr u32 kEncounterGaist = 0x28u;
constexpr u32 kEncounterAmmonite = 0x2Cu;
constexpr u32 kEncounterElder = 0x30u;
constexpr u32 kPartyPresetGarrFlashback = 9u;

// --- SCENA08: Adult Timeskip, Dauna Mine Zombie Dragon, Ogre Road, Garr's Temple ---
void Scena08Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdAdultTimeskip, kBgmAdultMine, adult_detail::kPartyPresetAdultCore);
}

void Scena08Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        if (st.sub_step == 0u) {
            EmitScenarioSparkTri(host.prim_emitter, adult_detail::kEmblemPosX, adult_detail::kEmblemPosY,
                                 adult_detail::kTopBarHeightPx);
            adult_detail::EmitBattle(host, kAreaDaunaMineAdult, kEncounterZombieDragon);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAdultZombieDragonCleared, true);
            adult_detail::FinishStep(st);
        }
        break;
    case 2u:
        if (st.sub_step == 0u) {
            adult_detail::EmitMsg(host, kAreaOgreRoad, 1u);
            st.sub_step = 1u;
        } else if (!st.message_busy) {
            host.SetFlag(kFlagAdultReiReunited, true);
            adult_detail::FinishStep(st);
        }
        break;
    case adult_detail::kStepThree:
        if (st.sub_step == 0u) {
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, adult_detail::kScreenWidthPx, adult_detail::kTopBarHeightPx,
                                    kPsxGouraudNeutral, kPsxGouraudNeutral, adult_detail::kBrightColor,
                                    PsxAbrMode::Additive});
            host.SetFlag(kFlagAdultGarrTempleCleared, true);
            adult_detail::EmitAdvance(host, kScenarioIdHiddenFactory);
            adult_detail::FinishStep(st);
        }
        break;
    default:
        break;
    }
}

void Scena08Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena08Dispatch(host, host.state.step);
}

i32 Scena08Probe(ScenarioHost& host, u16 x, u16 y) {
    if ((host.state.area_id == kAreaMcNeilFarm || host.state.area_id == kAreaDaunaMineAdult) &&
        !host.TestFlag(kFlagAdultZombieDragonCleared) && x == kScena08FarmX && y == kScena08FarmY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaOgreRoad && !host.TestFlag(kFlagAdultReiReunited) && x == kScena08OgreX &&
        y == kScena08OgreY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    if (host.state.area_id == kAreaGarrTemple && !host.TestFlag(kFlagAdultGarrTempleCleared) && x == kScena08TempleX &&
        y == kScena08TempleY) {
        adult_detail::ActivateStep(host.state, adult_detail::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA09: Hidden Factory, Huge Slug, Yggdrasil ---
void Scena09Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdHiddenFactory, kBgmFactory, adult_detail::kPartyPresetAdultCore);
}

void Scena09Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (st.sub_step == 0u) {
            EmitScenarioSparkTri(host.prim_emitter, adult_detail::kEmblemPosX, adult_detail::kEmblemPosY,
                                 adult_detail::kCreditsGlyphSize);
            adult_detail::EmitBattle(host, kAreaHiddenFactorySlug, kEncounterHugeSlug);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagHiddenFactoryCleared, true);
            adult_detail::FinishStep(st);
        }
    } else if (step == 2u) {
        host.SetFlag(kFlagYggdrasilCommuneDone, true);
        adult_detail::EmitAdvance(host, kScenarioIdSeaAndGuild);
        adult_detail::FinishStep(st);
    }
}

void Scena09Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena09Dispatch(host, host.state.step);
}

i32 Scena09Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaHiddenFactorySlug && !host.TestFlag(kFlagHiddenFactoryCleared) &&
        x == kScena09FactoryX && y == kScena09FactoryY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaYggdrasilWyndia && !host.TestFlag(kFlagYggdrasilCommuneDone) &&
        x == kScena09YggdrasilX && y == kScena09YggdrasilY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA10: Cliff Gaist, Ship Parts Board, Garr Flashback, Machine Guild Dock ---
void Scena10Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdSeaAndGuild, kBgmGuildDock, kPartyPresetGarrFlashback);
}

void Scena10Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (st.sub_step == 0u) {
            adult_detail::EmitBattle(host, kAreaCliffGaist, kEncounterGaist);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagGaistDefeated, true);
            adult_detail::FinishStep(st);
        }
    } else if (step == 2u) {
        if (st.script_vars[0] >= kScena10PartsRequired) {
            host.SetFlag(kFlagShipPartsComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
            adult_detail::EmitWarp(host, kAreaMachineGuildDock, kScena10PartsX, kScena10PartsY);
            adult_detail::EmitAdvance(host, kScenarioIdShisuVoyage);
        } else {
            adult_detail::EmitMsg(host, kAreaSteelGrave, 1u);
        }
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena10Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena10Dispatch(host, host.state.step);
}

i32 Scena10Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaCliffGaist && !host.TestFlag(kFlagGaistDefeated) && x == kScena10GaistX &&
        y == kScena10GaistY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaSteelGrave || host.state.area_id == kAreaMachineGuildDock) &&
        !host.TestFlag(kFlagShipPartsComplete) && x == kScena10PartsX && y == kScena10PartsY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA11: Mariner Voyage, Shisu Cooking / Herb Mini-Arc, Parch, Zig Boat ---
void Scena11Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdShisuVoyage, kBgmSeaVoyage, adult_detail::kPartyPresetAdultCore);
}

void Scena11Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagShisuDishServed, true);
        adult_detail::EmitMsg(host, kAreaParchShisu, 1u);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        host.SetFlag(kFlagZigBoatCrossed, true);
        adult_detail::EmitWarp(host, kAreaBlackShipBoost, kScena12BoostX, kScena12BoostY);
        adult_detail::EmitAdvance(host, kScenarioIdBlackShip);
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena11Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena11Dispatch(host, host.state.step);
}

i32 Scena11Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaParchShisu && !host.TestFlag(kFlagShisuDishServed) && x == kScena11ShisuX &&
        y == kScena11ShisuY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaZigBoat && !host.TestFlag(kFlagZigBoatCrossed) && x == kScena11BoatX &&
        y == kScena11BoatY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA12: Black Ship Boost Counter & Ammonite Boss ---
void Scena12Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdBlackShip, kBgmBlackShip, adult_detail::kPartyPresetAdultCore);
}

void Scena12Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        EmitScenarioEffectQuad(host.prim_emitter, {0.0f, adult_detail::kEmblemPosY, adult_detail::kScreenWidthPx,
                                                   adult_detail::kCreditsGlyphSize, adult_detail::kBrightColor,
                                                   kPsxGouraudNeutral, adult_detail::kDimColor, PsxAbrMode::Additive});
        ++st.script_vars[0];
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeBoostPulse});
        if (st.script_vars[0] >= kBoostTargetTicks) {
            host.SetFlag(kFlagBlackShipBoostCleared, true);
            st.script_active = false;
            st.step = 0u;
        }
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            adult_detail::EmitBattle(host, kAreaBlackShipAmmonite, kEncounterAmmonite);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAmmoniteDefeated, true);
            adult_detail::EmitAdvance(host, kScenarioIdDragnier);
            adult_detail::FinishStep(st);
        }
    }
}

void Scena12Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena12Dispatch(host, host.state.step);
}

i32 Scena12Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaBlackShipBoost && !host.TestFlag(kFlagBlackShipBoostCleared) &&
        x == kScena12BoostX && y == kScena12BoostY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaBlackShipAmmonite && !host.TestFlag(kFlagAmmoniteDefeated) &&
        x == kScena12AmmoniteX && y == kScena12AmmoniteY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA13: Container Yard, Kombinat, Dragnier Surface & Elder ---
void Scena13Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdDragnier, kBgmDragnier, adult_detail::kPartyPresetAdultCore);
}

void Scena13Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagContainerYardCleared, true);
        adult_detail::EmitWarp(host, kAreaDragnierSurface, kScena13ElderX, kScena13ElderY);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, adult_detail::kScreenWidthPx, adult_detail::kEmblemPosY,
                                    adult_detail::kDimColor, adult_detail::kDimColor, adult_detail::kDimColor,
                                    PsxAbrMode::HalfAlpha});
            adult_detail::EmitBattle(host, kAreaDragnierElder, kEncounterElder);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagDragnierElderDefeated, true);
            adult_detail::EmitAdvance(host, kScenarioIdDesertCaerXhan);
            adult_detail::FinishStep(st);
        }
    }
}

void Scena13Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena13Dispatch(host, host.state.step);
}

i32 Scena13Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaContainerYard && !host.TestFlag(kFlagContainerYardCleared) &&
        x == kScena13ContainerX && y == kScena13ContainerY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaDragnierSurface || host.state.area_id == kAreaDragnierElder) &&
        !host.TestFlag(kFlagDragnierElderDefeated) && x == kScena13ElderX && y == kScena13ElderY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

} // namespace

ScenarioProgram MakeScena08Program() noexcept {
    return {kScenarioIdAdultTimeskip, "scena08", Scena08Init, Scena08Frame, Scena08Probe, Scena08Dispatch};
}
ScenarioProgram MakeScena09Program() noexcept {
    return {kScenarioIdHiddenFactory, "scena09", Scena09Init, Scena09Frame, Scena09Probe, Scena09Dispatch};
}
ScenarioProgram MakeScena10Program() noexcept {
    return {kScenarioIdSeaAndGuild, "scena10", Scena10Init, Scena10Frame, Scena10Probe, Scena10Dispatch};
}
ScenarioProgram MakeScena11Program() noexcept {
    return {kScenarioIdShisuVoyage, "scena11", Scena11Init, Scena11Frame, Scena11Probe, Scena11Dispatch};
}
ScenarioProgram MakeScena12Program() noexcept {
    return {kScenarioIdBlackShip, "scena12", Scena12Init, Scena12Frame, Scena12Probe, Scena12Dispatch};
}
ScenarioProgram MakeScena13Program() noexcept {
    return {kScenarioIdDragnier, "scena13", Scena13Init, Scena13Frame, Scena13Probe, Scena13Dispatch};
}

} // namespace bof3::story

// --- Late Adult Scenarios (SCENA14..SCENA19) ---
namespace bof3::story {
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
    InitScenarioBase(host, kScenarioIdDesertCaerXhan, kBgmDesert, adult_detail::kPartyPresetAdultCore);
}

void Scena14Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        adult_detail::EmitWarp(host, kAreaDesertMap, kScena14OasisX, kScena14OasisY);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        adult_detail::StepBattleFlag(host, kAreaDesertManmo, kEncounterManmo, kFlagDesertCrossed);
    } else if (step == adult_detail::kStepThree) {
        host.SetFlag(kFlagCaerXhanLiftCleared, true);
        adult_detail::EmitWarp(host, kAreaMyriaWorkers, kScena15ChimeraX, kScena15ChimeraY);
        adult_detail::EmitAdvance(host, kScenarioIdMyriaStation);
        st.script_active = false;
        st.step = 0u;
    }
}

i32 Scena14Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaOasis && x == kScena14OasisX && y == kScena14OasisY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaDesertMap || host.state.area_id == kAreaDesertManmo) &&
        !host.TestFlag(kFlagDesertCrossed) && x == kScena14ManmoX && y == kScena14ManmoY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    if ((host.state.area_id == kAreaCaerXhanLift || host.state.area_id == kAreaCaerXhanLiftRide) &&
        !host.TestFlag(kFlagCaerXhanLiftCleared) && x == kScena14LiftX && y == kScena14LiftY) {
        adult_detail::ActivateStep(host.state, adult_detail::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA15: Myria Station, Chimera, Teepo, Myria Choice ---
void Scena15Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdMyriaStation, kBgmMyriaStation, adult_detail::kPartyPresetAdultCore);
}

void RunScena15MyriaChoice(ScenarioHost& host) {
    auto& st = host.state;
    const auto choice = static_cast<MyriaEndingChoice>(st.script_vars[0]);
    if (choice == MyriaEndingChoice::Accept) {
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kGrayscaleFadeOwnerId, kGrayscaleShade, kGrayscaleShade,
                                                      kGrayscaleShade, 1u);
            EmitScenarioEffectQuad(host.prim_emitter,
                                   {0.0f, 0.0f, adult_detail::kScreenWidthPx, adult_detail::kScreenWidthPx,
                                    adult_detail::kDimColor, adult_detail::kDimColor, adult_detail::kDimColor,
                                    PsxAbrMode::HalfAlpha});
        }
        host.SetFlag(kFlagEndingBadAccepted, true);
        adult_detail::EmitMsg(host, kAreaMyriaRoom, 2u);
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
        adult_detail::FinishStep(st);
        return;
    }
    if (choice == MyriaEndingChoice::Refuse) {
        if (st.sub_step == 0u) {
            adult_detail::EmitBattle(host, kAreaMyriaFight, kEncounterMyriaFinal);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMyriaFinalDefeated, true);
            st.step = adult_detail::kStepFour;
            st.sub_step = 0u;
        }
    }
}

void Scena15Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        adult_detail::StepBattleFlag(host, kAreaMyriaChimera, kEncounterChimera, kFlagMyriaChimeraDefeated);
        break;
    case 2u:
        adult_detail::StepBattleFlag(host, kAreaEdenTeepo, kEncounterTeepoDragonLord, kFlagMyriaTeepoDefeated);
        break;
    case adult_detail::kStepThree:
        RunScena15MyriaChoice(host);
        break;
    case adult_detail::kStepFour:
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeCollapseShake});
        ++st.sub_step;
        if (st.sub_step >= kCollapsePulseCount) {
            host.SetFlag(kFlagMyriaEscapeComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
            adult_detail::EmitWarp(host, kAreaEndGameSave, kScena17SaveX, kScena17SaveY);
            adult_detail::EmitAdvance(host, kScenarioIdEndingCredits);
            adult_detail::FinishStep(st);
        }
        break;
    default:
        break;
    }
}

i32 Scena15Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaChimera && !host.TestFlag(kFlagMyriaChimeraDefeated) && x == kScena15ChimeraX &&
        y == kScena15ChimeraY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaEdenTeepo || host.state.area_id == kAreaMyriaAfterSamples) &&
        !host.TestFlag(kFlagMyriaTeepoDefeated) && x == kScena15TeepoX && y == kScena15TeepoY) {
        adult_detail::ActivateStep(host.state, 2u);
        return 1;
    }
    if (host.state.area_id == kAreaMyriaRoom && !host.TestFlag(kFlagMyriaEscapeComplete) && x == kScena15MyriaX &&
        y == kScena15MyriaY) {
        adult_detail::ActivateStep(host.state, adult_detail::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA16: Adult Transition / Palette Restore & Mine/Title Re-entry Setup ---
void Scena16Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdAdultTransition, kBgmTitleSetup, adult_detail::kPartyPresetYoungRyuTeepoRei);
    if (host.prim_emitter != nullptr) {
        (void)host.prim_emitter->AllocPaletteFade(kPaletteRestoreOwnerId, 0, 0, 0, 0u);
    }
}

void Scena16Dispatch(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if (host.prim_emitter != nullptr) host.prim_emitter->FreePaletteFadeByOwner(kPaletteRestoreOwnerId);
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeIn});
    adult_detail::EmitWarp(host, kAreaDaunaMineEntrance, kScena16SetupX, kScena16SetupY);
    host.state.script_active = false;
    host.state.step = 0u;
}

i32 Scena16Probe(ScenarioHost& host, u16 x, u16 y) {
    if (x == kScena16SetupX && y == kScena16SetupY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA17: Good Ending Flyover, Staff Roll Credits, Clear Save ---
void Scena17Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdEndingCredits, kEndingBgmId, adult_detail::kPartyPresetAdultCore);
    host.state.step = 1u;
    host.state.timer = kEndingFlyoverTicks;
    host.state.script_vars[0] = static_cast<u8>(kEndingDefaultCreditLines);
    host.state.script_active = true;
    adult_detail::EmitWarp(host, kAreaEndGameSave, kScena17SaveX, kScena17SaveY);
}

void Scena17Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        EmitScenarioEffectQuad(host.prim_emitter, {0.0f, 0.0f, adult_detail::kScreenWidthPx,
                                                   adult_detail::kTopBarHeightPx, 0u, 0u, 0u, PsxAbrMode::HalfAlpha});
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
                {adult_detail::kCreditsOriginX, static_cast<f32>(st.sub_step) * adult_detail::kCreditsGlyphSize, 0.0f},
                {adult_detail::kCreditsGlyphSize, adult_detail::kCreditsGlyphSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                kCreditsFontTextureId, adult_detail::kEffectOtZFront, adult_detail::kEffectLayerUi);
        }
        if (++st.sub_step >= st.script_vars[0]) {
            host.SetFlag(kFlagCreditsRollComplete, true);
            st.step = adult_detail::kStepThree;
            st.sub_step = 0u;
        }
        break;
    case adult_detail::kStepThree:
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt({adult_detail::kEmblemPosX, adult_detail::kEmblemPosY, 0.0f},
                                        {adult_detail::kEmblemSize, adult_detail::kEmblemSize}, {0.0f, 0.0f},
                                        {1.0f, 1.0f}, kEndingEmblemTextureId, adult_detail::kEffectOtZFront,
                                        adult_detail::kEffectLayerUi);
        }
        host.SetFlag(kFlagClearSaveComplete, true);
        for (u32 f = kClearSaveResetFlagFirst; f < kClearSaveResetFlagEnd; ++f) host.SetFlag(f, false);
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kClearSaveBgmId});
        adult_detail::EmitWarp(host, kClearSaveSpawnArea, kClearSaveSpawnX, kClearSaveSpawnY);
        st.step = adult_detail::kStepFour;
        break;
    case adult_detail::kStepFour:
        adult_detail::EmitAdvance(host, kScenarioIdNewGamePlus);
        adult_detail::FinishStep(st);
        break;
    default:
        break;
    }
}

i32 Scena17Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaEndGameSave && x == kScena17SaveX && y == kScena17SaveY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA18: Post-Game Mode & Rematch Dispatch ---
void Scena18Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdPostGameRematch, kClearSaveBgmId, adult_detail::kPartyPresetYoungRyuTeepoRei);
}

void Scena18Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.Emit(
            ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = adult_detail::kPartyPresetAdultCore});
        adult_detail::EmitBattle(host, kAreaMyriaFight, kEncounterMyriaFinal);
        st.step = 2u;
    } else if (step == 2u && !st.battle_busy) {
        host.SetFlag(kFlagMyriaFinalDefeated, true);
        st.script_active = false;
        st.step = 0u;
    }
}

i32 Scena18Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaRoom && x == kScena18RematchX && y == kScena18RematchY) {
        adult_detail::ActivateStep(host.state, 1u);
        return 0;
    }
    return -1;
}

// --- SCENA19: NewGame+ Launch & Retail PADR1 Actor Spawn Dispatch ---
void Scena19Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdNewGamePlus, kClearSaveBgmId, adult_detail::kPartyPresetYoungRyuTeepoRei);
}

void Scena19Dispatch(ScenarioHost& host, u8 step) {
    if (step != 1u) return;
    if ((host.state.pressed_mask & kPadR1Mask) != 0u) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kDebugActorSpawnType});
    }
    host.SetFlag(kFlagNewGamePlusArmed, true);
    adult_detail::EmitWarp(host, kAreaDaunaMineEntrance, kScena16SetupX, kScena16SetupY);
    adult_detail::EmitAdvance(host, kScenarioIdDaunaMine);
    host.state.script_active = false;
    host.state.step = 0u;
}

i32 Scena19Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kClearSaveSpawnArea && x == kScena19NgPlusX && y == kScena19NgPlusY) {
        adult_detail::ActivateStep(host.state, 1u);
        return kProbeIndexThird;
    }
    return -1;
}

} // namespace

ScenarioProgram MakeScena14Program() noexcept {
    return {kScenarioIdDesertCaerXhan,
            "scena14",
            Scena14Init,
            adult_detail::AdultFrame<Scena14Dispatch>,
            Scena14Probe,
            Scena14Dispatch};
}
ScenarioProgram MakeScena15Program() noexcept {
    return {kScenarioIdMyriaStation, "scena15", Scena15Init, adult_detail::AdultFrame<Scena15Dispatch>, Scena15Probe,
            Scena15Dispatch};
}
ScenarioProgram MakeScena16Program() noexcept {
    return {kScenarioIdAdultTransition,
            "scena16",
            Scena16Init,
            adult_detail::AdultFrame<Scena16Dispatch>,
            Scena16Probe,
            Scena16Dispatch};
}
ScenarioProgram MakeScena17Program() noexcept {
    return {kScenarioIdEndingCredits, "scena17", Scena17Init, adult_detail::AdultFrame<Scena17Dispatch>, Scena17Probe,
            Scena17Dispatch};
}
ScenarioProgram MakeScena18Program() noexcept {
    return {kScenarioIdPostGameRematch,
            "scena18",
            Scena18Init,
            adult_detail::AdultFrame<Scena18Dispatch>,
            Scena18Probe,
            Scena18Dispatch};
}
ScenarioProgram MakeScena19Program() noexcept {
    return {kScenarioIdNewGamePlus, "scena19",      Scena19Init, adult_detail::AdultFrame<Scena19Dispatch>,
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

} // namespace bof3::story
