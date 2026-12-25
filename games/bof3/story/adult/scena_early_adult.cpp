// [bof3:adult_mine] Source: SCENA08..SCENA12 (emi/scenario/scena08..12/00 :: Scene_CheckAdultStep,
// Scene_Scenario9..12TestStepTrigger)
#include "scena_adult_internal.hpp"

#include <array>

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
    internal::InitAdultScenarioBase(host, kScenarioIdAdultTimeskip, kBgmAdultMine, internal::kPartyPresetAdultCore);
}

void Scena08Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        if (st.sub_step == 0u) {
            internal::EmitAdultSparkTri(host.prim_emitter, internal::kEmblemPosX, internal::kEmblemPosY,
                                        internal::kTopBarHeightPx);
            internal::EmitBattle(host, kAreaDaunaMineAdult, kEncounterZombieDragon);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAdultZombieDragonCleared, true);
            internal::FinishStep(st);
        }
        break;
    case 2u:
        if (st.sub_step == 0u) {
            internal::EmitMsg(host, kAreaOgreRoad, 1u);
            st.sub_step = 1u;
        } else if (!st.message_busy) {
            host.SetFlag(kFlagAdultReiReunited, true);
            internal::FinishStep(st);
        }
        break;
    case internal::kStepThree:
        if (st.sub_step == 0u) {
            internal::EmitAdultEffectQuad(
                host.prim_emitter, {0.0f, 0.0f, internal::kScreenWidthPx, internal::kTopBarHeightPx, kPsxGouraudNeutral,
                                    kPsxGouraudNeutral, internal::kBrightColor, PsxAbrMode::Additive});
            host.SetFlag(kFlagAdultGarrTempleCleared, true);
            internal::EmitAdvance(host, kScenarioIdHiddenFactory);
            internal::FinishStep(st);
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
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaOgreRoad && !host.TestFlag(kFlagAdultReiReunited) && x == kScena08OgreX &&
        y == kScena08OgreY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    if (host.state.area_id == kAreaGarrTemple && !host.TestFlag(kFlagAdultGarrTempleCleared) && x == kScena08TempleX &&
        y == kScena08TempleY) {
        internal::ActivateStep(host.state, internal::kStepThree);
        return 2;
    }
    return -1;
}

// --- SCENA09: Hidden Factory, Huge Slug, Yggdrasil ---
void Scena09Init(ScenarioHost& host) {
    internal::InitAdultScenarioBase(host, kScenarioIdHiddenFactory, kBgmFactory, internal::kPartyPresetAdultCore);
}

void Scena09Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (st.sub_step == 0u) {
            internal::EmitAdultSparkTri(host.prim_emitter, internal::kEmblemPosX, internal::kEmblemPosY,
                                        internal::kCreditsGlyphSize);
            internal::EmitBattle(host, kAreaHiddenFactorySlug, kEncounterHugeSlug);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagHiddenFactoryCleared, true);
            internal::FinishStep(st);
        }
    } else if (step == 2u) {
        host.SetFlag(kFlagYggdrasilCommuneDone, true);
        internal::EmitAdvance(host, kScenarioIdSeaAndGuild);
        internal::FinishStep(st);
    }
}

void Scena09Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Scena09Dispatch(host, host.state.step);
}

i32 Scena09Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaHiddenFactorySlug && !host.TestFlag(kFlagHiddenFactoryCleared) &&
        x == kScena09FactoryX && y == kScena09FactoryY) {
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaYggdrasilWyndia && !host.TestFlag(kFlagYggdrasilCommuneDone) &&
        x == kScena09YggdrasilX && y == kScena09YggdrasilY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA10: Cliff Gaist, Ship Parts Board, Garr Flashback, Machine Guild Dock ---
void Scena10Init(ScenarioHost& host) {
    internal::InitAdultScenarioBase(host, kScenarioIdSeaAndGuild, kBgmGuildDock, kPartyPresetGarrFlashback);
}

void Scena10Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (st.sub_step == 0u) {
            internal::EmitBattle(host, kAreaCliffGaist, kEncounterGaist);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagGaistDefeated, true);
            internal::FinishStep(st);
        }
    } else if (step == 2u) {
        if (st.script_vars[0] >= kScena10PartsRequired) {
            host.SetFlag(kFlagShipPartsComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
            internal::EmitWarp(host, kAreaMachineGuildDock, kScena10PartsX, kScena10PartsY);
            internal::EmitAdvance(host, kScenarioIdShisuVoyage);
        } else {
            internal::EmitMsg(host, kAreaSteelGrave, 1u);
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
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaSteelGrave || host.state.area_id == kAreaMachineGuildDock) &&
        !host.TestFlag(kFlagShipPartsComplete) && x == kScena10PartsX && y == kScena10PartsY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA11: Mariner Voyage, Shisu Cooking / Herb Mini-Arc, Parch, Zig Boat ---
void Scena11Init(ScenarioHost& host) {
    internal::InitAdultScenarioBase(host, kScenarioIdShisuVoyage, kBgmSeaVoyage, internal::kPartyPresetAdultCore);
}

void Scena11Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagShisuDishServed, true);
        internal::EmitMsg(host, kAreaParchShisu, 1u);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        host.SetFlag(kFlagZigBoatCrossed, true);
        internal::EmitWarp(host, kAreaBlackShipBoost, kScena12BoostX, kScena12BoostY);
        internal::EmitAdvance(host, kScenarioIdBlackShip);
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
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaZigBoat && !host.TestFlag(kFlagZigBoatCrossed) && x == kScena11BoatX &&
        y == kScena11BoatY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA12: Black Ship Boost Counter & Ammonite Boss ---
void Scena12Init(ScenarioHost& host) {
    internal::InitAdultScenarioBase(host, kScenarioIdBlackShip, kBgmBlackShip, internal::kPartyPresetAdultCore);
}

void Scena12Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        internal::EmitAdultEffectQuad(
            host.prim_emitter, {0.0f, internal::kEmblemPosY, internal::kScreenWidthPx, internal::kCreditsGlyphSize,
                                internal::kBrightColor, kPsxGouraudNeutral, internal::kDimColor, PsxAbrMode::Additive});
        ++st.script_vars[0];
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeBoostPulse});
        if (st.script_vars[0] >= kBoostTargetTicks) {
            host.SetFlag(kFlagBlackShipBoostCleared, true);
            st.script_active = false;
            st.step = 0u;
        }
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            internal::EmitBattle(host, kAreaBlackShipAmmonite, kEncounterAmmonite);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAmmoniteDefeated, true);
            internal::EmitAdvance(host, kScenarioIdDragnier);
            internal::FinishStep(st);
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
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if (host.state.area_id == kAreaBlackShipAmmonite && !host.TestFlag(kFlagAmmoniteDefeated) &&
        x == kScena12AmmoniteX && y == kScena12AmmoniteY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

// --- SCENA13: Container Yard, Kombinat, Dragnier Surface & Elder ---
void Scena13Init(ScenarioHost& host) {
    internal::InitAdultScenarioBase(host, kScenarioIdDragnier, kBgmDragnier, internal::kPartyPresetAdultCore);
}

void Scena13Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagContainerYardCleared, true);
        internal::EmitWarp(host, kAreaDragnierSurface, kScena13ElderX, kScena13ElderY);
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            internal::EmitAdultEffectQuad(
                host.prim_emitter, {0.0f, 0.0f, internal::kScreenWidthPx, internal::kEmblemPosY, internal::kDimColor,
                                    internal::kDimColor, internal::kDimColor, PsxAbrMode::HalfAlpha});
            internal::EmitBattle(host, kAreaDragnierElder, kEncounterElder);
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagDragnierElderDefeated, true);
            internal::EmitAdvance(host, kScenarioIdDesertCaerXhan);
            internal::FinishStep(st);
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
        internal::ActivateStep(host.state, 1u);
        return 0;
    }
    if ((host.state.area_id == kAreaDragnierSurface || host.state.area_id == kAreaDragnierElder) &&
        !host.TestFlag(kFlagDragnierElderDefeated) && x == kScena13ElderX && y == kScena13ElderY) {
        internal::ActivateStep(host.state, 2u);
        return 1;
    }
    return -1;
}

} // namespace

namespace internal {

void InitAdultScenarioBase(ScenarioHost& host, u32 scenario_id, u32 bgm_id, u32 party_preset) {
    host.state.scenario_id = static_cast<u8>(scenario_id);
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = party_preset});
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = bgm_id});
}

void EmitAdultEffectQuad(PsxPrimEmitter* emitter, const EffectQuadSpec& spec) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {spec.x0, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
    }};
    emitter->EmitPolyG4(quad, kEffectOtZFront, kEffectLayerFront, true, spec.abr, true);
}

void EmitAdultSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {cx, cy - radius, 0.0f}, .r = kBrightColor, .g = kBrightColor, .b = kPsxGouraudNeutral},
        {.position = {cx + radius, cy + radius, 0.0f}, .r = kPsxGouraudNeutral, .g = kBrightColor, .b = kBrightColor},
        {.position = {cx - radius, cy + radius, 0.0f}, .r = kBrightColor, .g = kPsxGouraudNeutral, .b = kBrightColor},
    }};
    emitter->EmitPolyG3(tri, kEffectOtZMid, kEffectLayerFront, true, PsxAbrMode::Additive, true);
}

} // namespace internal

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
