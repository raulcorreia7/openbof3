#include <bof3/overlays/scenario/scena_adult.hpp>

#include <array>

namespace bof3::overlays {
namespace {

// Retail area IDs used across SCENA08..SCENA19.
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
constexpr u32 kAreaDaunaMineEntrance = 23u;

// Retail trigger cells & constants.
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

// Retail BGM, SE, encounter, and party preset IDs.
constexpr u32 kBgmAdultMine = 0x30u;
constexpr u32 kBgmFactory = 0x35u;
constexpr u32 kBgmGuildDock = 0x3Au;
constexpr u32 kBgmSeaVoyage = 0x3Eu;
constexpr u32 kBgmBlackShip = 0x42u;
constexpr u32 kBgmDragnier = 0x48u;
constexpr u32 kBgmDesert = 0x4Cu;
constexpr u32 kBgmMyriaStation = 0x52u;
constexpr u32 kBgmTitleSetup = 0x01u;
constexpr u32 kSeCollapseShake = 0x24u;
constexpr u32 kSeBoostPulse = 0x28u;

constexpr u32 kEncounterZombieDragon = 0x20u;
constexpr u32 kEncounterHugeSlug = 0x24u;
constexpr u32 kEncounterGaist = 0x28u;
constexpr u32 kEncounterAmmonite = 0x2Cu;
constexpr u32 kEncounterElder = 0x30u;
constexpr u32 kEncounterManmo = 0x34u;
constexpr u32 kEncounterChimera = 0x38u;
constexpr u32 kEncounterTeepoDragonLord = 0x3Cu;
constexpr u32 kEncounterMyriaFinal = 0x3Fu;

constexpr u32 kPartyPresetAdultCore = 8u;
constexpr u32 kPartyPresetGarrFlashback = 9u;
constexpr u32 kPartyPresetYoungRyuTeepoRei = 1u;

// Retail PS1 primitive/effect constants.
constexpr i32 kEffectOtZFront = 12;
constexpr i32 kEffectOtZMid = 24;
constexpr u32 kEffectLayerFront = 3u;
constexpr u32 kEffectLayerUi = 4u;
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
constexpr u8 kStepMax = 4u;
constexpr u8 kStepThree = 3u;
constexpr u8 kStepFour = 4u;
constexpr u8 kStepFive = 5u;
constexpr f32 kScreenWidthPx = 320.0f;
constexpr f32 kTopBarHeightPx = 24.0f;
constexpr f32 kCreditsOriginX = 16.0f;
constexpr f32 kCreditsGlyphSize = 16.0f;
constexpr f32 kEmblemSize = 64.0f;
constexpr f32 kEmblemPosX = 128.0f;
constexpr f32 kEmblemPosY = 88.0f;
constexpr u8 kDimColor = 0x40u;
constexpr u8 kBrightColor = 0xE0u;
constexpr i32 kProbeIndexThird = 3;

void InitScenarioBase(ScenarioHost& host, u32 scenario_id, u32 bgm_id, u32 party_preset) {
    host.state.scenario_id = static_cast<u8>(scenario_id);
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = party_preset});
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = bgm_id});
}

void EmitEffectQuad(PsxPrimEmitter* emitter, f32 x0, f32 y0, f32 w, f32 h, u8 r, u8 g, u8 b, PsxAbrMode abr) {
    if (emitter == nullptr) {
        return;
    }
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {x0, y0, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x0 + w, y0, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x0, y0 + h, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x0 + w, y0 + h, 0.0f}, .r = r, .g = g, .b = b},
    }};
    emitter->EmitPolyG4(quad, kEffectOtZFront, kEffectLayerFront, true, abr, true);
}

void EmitSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius) {
    if (emitter == nullptr) {
        return;
    }
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {cx, cy - radius, 0.0f}, .r = kBrightColor, .g = kBrightColor, .b = kPsxGouraudNeutral},
        {.position = {cx + radius, cy + radius, 0.0f}, .r = kPsxGouraudNeutral, .g = kBrightColor, .b = kBrightColor},
        {.position = {cx - radius, cy + radius, 0.0f}, .r = kBrightColor, .g = kPsxGouraudNeutral, .b = kBrightColor},
    }};
    emitter->EmitPolyG3(tri, kEffectOtZMid, kEffectLayerFront, true, PsxAbrMode::Additive, true);
}

// --- SCENA08: Adult Timeskip, Dauna Mine Zombie Dragon, Ogre Road, Garr's Temple ---
void Scena08Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdAdultTimeskip, kBgmAdultMine, kPartyPresetAdultCore);
}

void Scena08Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        if (st.sub_step == 0u) {
            EmitSparkTri(host.prim_emitter, kEmblemPosX, kEmblemPosY, kTopBarHeightPx);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaDaunaMineAdult,
                .param_a = kEncounterZombieDragon,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAdultZombieDragonCleared, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case 2u:
        if (st.sub_step == 0u) {
            host.Emit(
                ScenarioAction{.kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaOgreRoad, .param_a = 1u});
            st.sub_step = 1u;
        } else if (!st.message_busy) {
            host.SetFlag(kFlagAdultReiReunited, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kStepThree:
        if (st.sub_step == 0u) {
            EmitEffectQuad(host.prim_emitter, 0.0f, 0.0f, kScreenWidthPx, kTopBarHeightPx, kPsxGouraudNeutral,
                           kPsxGouraudNeutral, kBrightColor, PsxAbrMode::Additive);
            host.SetFlag(kFlagAdultGarrTempleCleared, true);
            host.Emit(
                ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdHiddenFactory});
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    default:
        break;
    }
}

void Scena08Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena08Dispatch(host, host.state.step);
    }
}

i32 Scena08Probe(ScenarioHost& host, u16 x, u16 y) {
    if ((host.state.area_id == kAreaMcNeilFarm || host.state.area_id == kAreaDaunaMineAdult) &&
        !host.TestFlag(kFlagAdultZombieDragonCleared) && x == kScena08FarmX && y == kScena08FarmY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if (host.state.area_id == kAreaOgreRoad && !host.TestFlag(kFlagAdultReiReunited) && x == kScena08OgreX &&
        y == kScena08OgreY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    if (host.state.area_id == kAreaGarrTemple && !host.TestFlag(kFlagAdultGarrTempleCleared) && x == kScena08TempleX &&
        y == kScena08TempleY) {
        host.state.step = kStepThree;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 2;
    }
    return -1;
}

// --- SCENA09: Hidden Factory, Huge Slug, Yggdrasil ---
void Scena09Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdHiddenFactory, kBgmFactory, kPartyPresetAdultCore);
}

void Scena09Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (st.sub_step == 0u) {
            EmitSparkTri(host.prim_emitter, kEmblemPosX, kEmblemPosY, kCreditsGlyphSize);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaHiddenFactorySlug,
                .param_a = kEncounterHugeSlug,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagHiddenFactoryCleared, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
    } else if (step == 2u) {
        host.SetFlag(kFlagYggdrasilCommuneDone, true);
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdSeaAndGuild});
        st.script_active = false;
        st.step = 0u;
        st.sub_step = 0u;
    }
}

void Scena09Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena09Dispatch(host, host.state.step);
    }
}

i32 Scena09Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaHiddenFactorySlug && !host.TestFlag(kFlagHiddenFactoryCleared) &&
        x == kScena09FactoryX && y == kScena09FactoryY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if (host.state.area_id == kAreaYggdrasilWyndia && !host.TestFlag(kFlagYggdrasilCommuneDone) &&
        x == kScena09YggdrasilX && y == kScena09YggdrasilY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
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
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaCliffGaist,
                .param_a = kEncounterGaist,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagGaistDefeated, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
    } else if (step == 2u) {
        if (st.script_vars[0] >= kScena10PartsRequired) {
            host.SetFlag(kFlagShipPartsComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::WarpArea,
                .area_id = kAreaMachineGuildDock,
                .param_a = kScena10PartsX,
                .param_b = kScena10PartsY,
            });
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdShisuVoyage});
            st.script_active = false;
            st.step = 0u;
        } else {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaSteelGrave, .param_a = 1u});
            st.script_active = false;
            st.step = 0u;
        }
    }
}

void Scena10Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena10Dispatch(host, host.state.step);
    }
}

i32 Scena10Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaCliffGaist && !host.TestFlag(kFlagGaistDefeated) && x == kScena10GaistX &&
        y == kScena10GaistY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if ((host.state.area_id == kAreaSteelGrave || host.state.area_id == kAreaMachineGuildDock) &&
        !host.TestFlag(kFlagShipPartsComplete) && x == kScena10PartsX && y == kScena10PartsY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    return -1;
}

// --- SCENA11: Mariner Voyage, Shisu Cooking / Herb Mini-Arc, Parch, Zig Boat ---
void Scena11Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdShisuVoyage, kBgmSeaVoyage, kPartyPresetAdultCore);
}

void Scena11Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagShisuDishServed, true);
        host.Emit(
            ScenarioAction{.kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaParchShisu, .param_a = 1u});
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        host.SetFlag(kFlagZigBoatCrossed, true);
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaBlackShipBoost,
            .param_a = kScena12BoostX,
            .param_b = kScena12BoostY,
        });
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdBlackShip});
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena11Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena11Dispatch(host, host.state.step);
    }
}

i32 Scena11Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaParchShisu && !host.TestFlag(kFlagShisuDishServed) && x == kScena11ShisuX &&
        y == kScena11ShisuY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if (host.state.area_id == kAreaZigBoat && !host.TestFlag(kFlagZigBoatCrossed) && x == kScena11BoatX &&
        y == kScena11BoatY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    return -1;
}

// --- SCENA12: Black Ship Boost Counter & Ammonite Boss ---
void Scena12Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdBlackShip, kBgmBlackShip, kPartyPresetAdultCore);
}

void Scena12Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        EmitEffectQuad(host.prim_emitter, 0.0f, kEmblemPosY, kScreenWidthPx, kCreditsGlyphSize, kBrightColor,
                       kPsxGouraudNeutral, kDimColor, PsxAbrMode::Additive);
        ++st.script_vars[0];
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeBoostPulse});
        if (st.script_vars[0] >= kBoostTargetTicks) {
            host.SetFlag(kFlagBlackShipBoostCleared, true);
            st.script_active = false;
            st.step = 0u;
        }
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaBlackShipAmmonite,
                .param_a = kEncounterAmmonite,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagAmmoniteDefeated, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdDragnier});
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
    }
}

void Scena12Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena12Dispatch(host, host.state.step);
    }
}

i32 Scena12Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaBlackShipBoost && !host.TestFlag(kFlagBlackShipBoostCleared) &&
        x == kScena12BoostX && y == kScena12BoostY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if (host.state.area_id == kAreaBlackShipAmmonite && !host.TestFlag(kFlagAmmoniteDefeated) &&
        x == kScena12AmmoniteX && y == kScena12AmmoniteY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    return -1;
}

// --- SCENA13: Container Yard, Kombinat, Dragnier Surface & Elder ---
void Scena13Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdDragnier, kBgmDragnier, kPartyPresetAdultCore);
}

void Scena13Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.SetFlag(kFlagContainerYardCleared, true);
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaDragnierSurface,
            .param_a = kScena13ElderX,
            .param_b = kScena13ElderY,
        });
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            EmitEffectQuad(host.prim_emitter, 0.0f, 0.0f, kScreenWidthPx, kEmblemPosY, kDimColor, kDimColor, kDimColor,
                           PsxAbrMode::HalfAlpha);
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaDragnierElder,
                .param_a = kEncounterElder,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagDragnierElderDefeated, true);
            host.Emit(
                ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdDesertCaerXhan});
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
    }
}

void Scena13Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena13Dispatch(host, host.state.step);
    }
}

i32 Scena13Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaContainerYard && !host.TestFlag(kFlagContainerYardCleared) &&
        x == kScena13ContainerX && y == kScena13ContainerY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if ((host.state.area_id == kAreaDragnierSurface || host.state.area_id == kAreaDragnierElder) &&
        !host.TestFlag(kFlagDragnierElderDefeated) && x == kScena13ElderX && y == kScena13ElderY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    return -1;
}

// --- SCENA14: Oasis, Desert of Death, Manmo, Caer Xhan Lift ---
void Scena14Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdDesertCaerXhan, kBgmDesert, kPartyPresetAdultCore);
}

void Scena14Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaDesertMap,
            .param_a = kScena14OasisX,
            .param_b = kScena14OasisY,
        });
        st.script_active = false;
        st.step = 0u;
    } else if (step == 2u) {
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaDesertManmo,
                .param_a = kEncounterManmo,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagDesertCrossed, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
    } else if (step == kStepThree) {
        host.SetFlag(kFlagCaerXhanLiftCleared, true);
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaMyriaWorkers,
            .param_a = kScena15ChimeraX,
            .param_b = kScena15ChimeraY,
        });
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdMyriaStation});
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena14Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena14Dispatch(host, host.state.step);
    }
}

i32 Scena14Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaOasis && x == kScena14OasisX && y == kScena14OasisY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if ((host.state.area_id == kAreaDesertMap || host.state.area_id == kAreaDesertManmo) &&
        !host.TestFlag(kFlagDesertCrossed) && x == kScena14ManmoX && y == kScena14ManmoY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    if ((host.state.area_id == kAreaCaerXhanLift || host.state.area_id == kAreaCaerXhanLiftRide) &&
        !host.TestFlag(kFlagCaerXhanLiftCleared) && x == kScena14LiftX && y == kScena14LiftY) {
        host.state.step = kStepThree;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 2;
    }
    return -1;
}

// --- SCENA15: Myria Station, Chimera, Teepo, Myria Choice (Accept Bad Ending / Refuse Final Boss + Collapse) ---
void Scena15Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdMyriaStation, kBgmMyriaStation, kPartyPresetAdultCore);
}

void RunScena15MyriaChoice(ScenarioHost& host) {
    auto& st = host.state;
    const auto choice = static_cast<MyriaEndingChoice>(st.script_vars[0]);
    if (choice == MyriaEndingChoice::Accept) {
        // Retail Bad Ending: grayscale fade + message + fade out.
        if (host.prim_emitter != nullptr) {
            (void)host.prim_emitter->AllocPaletteFade(kGrayscaleFadeOwnerId, kGrayscaleShade, kGrayscaleShade,
                                                      kGrayscaleShade, 1u);
            EmitEffectQuad(host.prim_emitter, 0.0f, 0.0f, kScreenWidthPx, kScreenWidthPx, kDimColor, kDimColor,
                           kDimColor, PsxAbrMode::HalfAlpha);
        }
        host.SetFlag(kFlagEndingBadAccepted, true);
        host.Emit(
            ScenarioAction{.kind = ScenarioAction::Kind::RequestMessage, .area_id = kAreaMyriaRoom, .param_a = 2u});
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
        st.script_active = false;
        st.step = 0u;
        st.sub_step = 0u;
        return;
    }
    if (choice == MyriaEndingChoice::Refuse) {
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaMyriaFight,
                .param_a = kEncounterMyriaFinal,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMyriaFinalDefeated, true);
            st.step = kStepFour;
            st.sub_step = 0u;
        }
    }
}

void Scena15Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaMyriaChimera,
                .param_a = kEncounterChimera,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMyriaChimeraDefeated, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case 2u:
        if (st.sub_step == 0u) {
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::StartBattle,
                .area_id = kAreaEdenTeepo,
                .param_a = kEncounterTeepoDragonLord,
            });
            st.sub_step = 1u;
        } else if (!st.battle_busy) {
            host.SetFlag(kFlagMyriaTeepoDefeated, true);
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    case kStepThree:
        RunScena15MyriaChoice(host);
        break;
    case kStepFour:
        // Collapse escape pulses (Scene_TickCollapsePulse) -> transition to SCENA17 Good Ending & Credits.
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kSeCollapseShake});
        ++st.sub_step;
        if (st.sub_step >= kCollapsePulseCount) {
            host.SetFlag(kFlagMyriaEscapeComplete, true);
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
            host.Emit(ScenarioAction{
                .kind = ScenarioAction::Kind::WarpArea,
                .area_id = kAreaEndGameSave,
                .param_a = kScena17SaveX,
                .param_b = kScena17SaveY,
            });
            host.Emit(
                ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdEndingCredits});
            st.script_active = false;
            st.step = 0u;
            st.sub_step = 0u;
        }
        break;
    default:
        break;
    }
}

void Scena15Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena15Dispatch(host, host.state.step);
    }
}

i32 Scena15Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaChimera && !host.TestFlag(kFlagMyriaChimeraDefeated) && x == kScena15ChimeraX &&
        y == kScena15ChimeraY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    if ((host.state.area_id == kAreaEdenTeepo || host.state.area_id == kAreaMyriaAfterSamples) &&
        !host.TestFlag(kFlagMyriaTeepoDefeated) && x == kScena15TeepoX && y == kScena15TeepoY) {
        host.state.step = 2u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 1;
    }
    if (host.state.area_id == kAreaMyriaRoom && !host.TestFlag(kFlagMyriaEscapeComplete) && x == kScena15MyriaX &&
        y == kScena15MyriaY) {
        host.state.step = kStepThree;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 2;
    }
    return -1;
}

// --- SCENA16: Adult Transition / Palette Restore & Mine/Title Re-entry Setup ---
void Scena16Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdAdultTransition, kBgmTitleSetup, kPartyPresetYoungRyuTeepoRei);
    if (host.prim_emitter != nullptr) {
        (void)host.prim_emitter->AllocPaletteFade(kPaletteRestoreOwnerId, 0, 0, 0, 0u);
    }
}

void Scena16Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->FreePaletteFadeByOwner(kPaletteRestoreOwnerId);
        }
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeIn});
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaDaunaMineEntrance,
            .param_a = kScena16SetupX,
            .param_b = kScena16SetupY,
        });
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena16Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena16Dispatch(host, host.state.step);
    }
}

i32 Scena16Probe(ScenarioHost& host, u16 x, u16 y) {
    if (x == kScena16SetupX && y == kScena16SetupY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    return -1;
}

// --- SCENA17: Good Ending Flyover, Staff Roll Credits, Iris/Emblem, Clear Save & NewGame+ ---
void Scena17Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdEndingCredits, kEndingBgmId, kPartyPresetAdultCore);
    host.state.step = 1u;
    host.state.timer = kEndingFlyoverTicks;
    host.state.script_vars[0] = static_cast<u8>(kEndingDefaultCreditLines);
    host.state.script_active = true;
    host.Emit(ScenarioAction{
        .kind = ScenarioAction::Kind::WarpArea,
        .area_id = kAreaEndGameSave,
        .param_a = kScena17SaveX,
        .param_b = kScena17SaveY,
    });
}

void Scena17Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    switch (step) {
    case 1u:
        // Good Ending flyover + top letterbox bar.
        EmitEffectQuad(host.prim_emitter, 0.0f, 0.0f, kScreenWidthPx, kTopBarHeightPx, 0u, 0u, 0u,
                       PsxAbrMode::HalfAlpha);
        if (st.timer > 0u) {
            --st.timer;
            return;
        }
        host.SetFlag(kFlagEndingGoodComplete, true);
        st.step = 2u;
        st.sub_step = 0u;
        break;
    case 2u:
        // Staff Roll credits scroll (advances one credit line per step tick in scenario host mode).
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt({kCreditsOriginX, static_cast<f32>(st.sub_step) * kCreditsGlyphSize, 0.0f},
                                        {kCreditsGlyphSize, kCreditsGlyphSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                                        kCreditsFontTextureId, kEffectOtZFront, kEffectLayerUi);
        }
        ++st.sub_step;
        if (st.sub_step >= st.script_vars[0]) {
            host.SetFlag(kFlagCreditsRollComplete, true);
            st.step = kStepThree;
            st.sub_step = 0u;
        }
        break;
    case kStepThree:
        // Epilogue Iris & Emblem + Clear Save setup (flag 146, reset flags 9..22, Dragnier Surface).
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->EmitSprt({kEmblemPosX, kEmblemPosY, 0.0f}, {kEmblemSize, kEmblemSize}, {0.0f, 0.0f},
                                        {1.0f, 1.0f}, kEndingEmblemTextureId, kEffectOtZFront, kEffectLayerUi);
        }
        host.SetFlag(kFlagClearSaveComplete, true);
        for (u32 flag_id = kClearSaveResetFlagFirst; flag_id < kClearSaveResetFlagEnd; ++flag_id) {
            host.SetFlag(flag_id, false);
        }
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = kClearSaveBgmId});
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kClearSaveSpawnArea,
            .param_a = kClearSaveSpawnX,
            .param_b = kClearSaveSpawnY,
        });
        st.step = kStepFour;
        break;
    case kStepFour:
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdNewGamePlus});
        st.script_active = false;
        st.step = 0u;
        st.sub_step = 0u;
        break;
    default:
        break;
    }
}

void Scena17Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena17Dispatch(host, host.state.step);
    }
}

i32 Scena17Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaEndGameSave && x == kScena17SaveX && y == kScena17SaveY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    return -1;
}

// --- SCENA18: Post-Game Mode & Rematch Dispatch ---
void Scena18Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdPostGameRematch, kClearSaveBgmId, kPartyPresetYoungRyuTeepoRei);
}

void Scena18Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = kPartyPresetAdultCore});
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::StartBattle,
            .area_id = kAreaMyriaFight,
            .param_a = kEncounterMyriaFinal,
        });
        st.step = 2u;
    } else if (step == 2u && !st.battle_busy) {
        host.SetFlag(kFlagMyriaFinalDefeated, true);
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena18Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena18Dispatch(host, host.state.step);
    }
}

i32 Scena18Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kAreaMyriaRoom && x == kScena18RematchX && y == kScena18RematchY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return 0;
    }
    return -1;
}

// --- SCENA19: NewGame+ Launch & Retail PADR1 Actor Spawn Dispatch ---
void Scena19Init(ScenarioHost& host) {
    InitScenarioBase(host, kScenarioIdNewGamePlus, kClearSaveBgmId, kPartyPresetYoungRyuTeepoRei);
}

void Scena19Dispatch(ScenarioHost& host, u8 step) {
    auto& st = host.state;
    if (step == 1u) {
        if ((st.pressed_mask & kPadR1Mask) != 0u) {
            host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = kDebugActorSpawnType});
        }
        host.SetFlag(kFlagNewGamePlusArmed, true);
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = kAreaDaunaMineEntrance,
            .param_a = kScena16SetupX,
            .param_b = kScena16SetupY,
        });
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = kScenarioIdDaunaMine});
        st.script_active = false;
        st.step = 0u;
    }
}

void Scena19Frame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        Scena19Dispatch(host, host.state.step);
    }
}

i32 Scena19Probe(ScenarioHost& host, u16 x, u16 y) {
    if (host.state.area_id == kClearSaveSpawnArea && x == kScena19NgPlusX && y == kScena19NgPlusY) {
        host.state.step = 1u;
        host.state.sub_step = 0u;
        host.state.script_active = true;
        return kProbeIndexThird;
    }
    return -1;
}

} // namespace

bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter) {
    if (credits.finished) {
        return true;
    }
    ++credits.frames_elapsed;
    if (emitter != nullptr) {
        for (u32 row = 0u; row < kCreditsVisibleRows; ++row) {
            const u32 line = credits.line_index + row;
            if (line < credits.total_lines) {
                const f32 y = static_cast<f32>(row * kCreditsLineHeightPx) - static_cast<f32>(credits.scroll_px);
                emitter->EmitSprt({kCreditsOriginX, y, 0.0f}, {kCreditsGlyphSize, kCreditsGlyphSize}, {0.0f, 0.0f},
                                  {1.0f, 1.0f}, kCreditsFontTextureId, kEffectOtZFront, kEffectLayerUi);
            }
        }
    }
    if (credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    ++credits.scroll_px;
    if (credits.scroll_px >= kCreditsLineHeightPx) {
        credits.scroll_px = 0u;
        ++credits.line_index;
        if (credits.line_index >= credits.total_lines) {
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

    constexpr std::array<u32, kStepFive + kStepMax> kStoryResetFlags{{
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
    for (u32 flag_id = kClearSaveResetFlagFirst; flag_id < kClearSaveResetFlagEnd; ++flag_id) {
        host.SetFlag(flag_id, false);
        result.cleared_flags.push_back(flag_id);
    }
    for (const u32 flag_id : kStoryResetFlags) {
        host.SetFlag(flag_id, false);
        result.cleared_flags.push_back(flag_id);
    }

    host.Emit(ScenarioAction{
        .kind = ScenarioAction::Kind::WarpArea,
        .area_id = result.start_area_id,
        .param_a = kScena16SetupX,
        .param_b = kScena16SetupY,
    });
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = result.start_scenario_id});
    return result;
}

ScenarioProgram MakeScena08Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdAdultTimeskip,
        .name = "scena08",
        .on_init = Scena08Init,
        .on_frame = Scena08Frame,
        .probe_position = Scena08Probe,
        .dispatch_state = Scena08Dispatch,
    };
}

ScenarioProgram MakeScena09Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdHiddenFactory,
        .name = "scena09",
        .on_init = Scena09Init,
        .on_frame = Scena09Frame,
        .probe_position = Scena09Probe,
        .dispatch_state = Scena09Dispatch,
    };
}

ScenarioProgram MakeScena10Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdSeaAndGuild,
        .name = "scena10",
        .on_init = Scena10Init,
        .on_frame = Scena10Frame,
        .probe_position = Scena10Probe,
        .dispatch_state = Scena10Dispatch,
    };
}

ScenarioProgram MakeScena11Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdShisuVoyage,
        .name = "scena11",
        .on_init = Scena11Init,
        .on_frame = Scena11Frame,
        .probe_position = Scena11Probe,
        .dispatch_state = Scena11Dispatch,
    };
}

ScenarioProgram MakeScena12Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdBlackShip,
        .name = "scena12",
        .on_init = Scena12Init,
        .on_frame = Scena12Frame,
        .probe_position = Scena12Probe,
        .dispatch_state = Scena12Dispatch,
    };
}

ScenarioProgram MakeScena13Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdDragnier,
        .name = "scena13",
        .on_init = Scena13Init,
        .on_frame = Scena13Frame,
        .probe_position = Scena13Probe,
        .dispatch_state = Scena13Dispatch,
    };
}

ScenarioProgram MakeScena14Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdDesertCaerXhan,
        .name = "scena14",
        .on_init = Scena14Init,
        .on_frame = Scena14Frame,
        .probe_position = Scena14Probe,
        .dispatch_state = Scena14Dispatch,
    };
}

ScenarioProgram MakeScena15Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdMyriaStation,
        .name = "scena15",
        .on_init = Scena15Init,
        .on_frame = Scena15Frame,
        .probe_position = Scena15Probe,
        .dispatch_state = Scena15Dispatch,
    };
}

ScenarioProgram MakeScena16Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdAdultTransition,
        .name = "scena16",
        .on_init = Scena16Init,
        .on_frame = Scena16Frame,
        .probe_position = Scena16Probe,
        .dispatch_state = Scena16Dispatch,
    };
}

ScenarioProgram MakeScena17Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdEndingCredits,
        .name = "scena17",
        .on_init = Scena17Init,
        .on_frame = Scena17Frame,
        .probe_position = Scena17Probe,
        .dispatch_state = Scena17Dispatch,
    };
}

ScenarioProgram MakeScena18Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdPostGameRematch,
        .name = "scena18",
        .on_init = Scena18Init,
        .on_frame = Scena18Frame,
        .probe_position = Scena18Probe,
        .dispatch_state = Scena18Dispatch,
    };
}

ScenarioProgram MakeScena19Program() noexcept {
    return ScenarioProgram{
        .scenario_id = kScenarioIdNewGamePlus,
        .name = "scena19",
        .on_init = Scena19Init,
        .on_frame = Scena19Frame,
        .probe_position = Scena19Probe,
        .dispatch_state = Scena19Dispatch,
    };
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
    for (const auto& prog : programs) {
        registry.Register(prog.scenario_id, prog.name, prog);
    }
}

} // namespace bof3::overlays
