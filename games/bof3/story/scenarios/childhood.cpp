// [bof3:story.childhood] Childhood chapters: McNeil Manor -> Angel Tower (SCENA02..SCENA07).
// Source: bof3-decomp src/overlays/scenario/scena02/00/ .. scena07/00/
#include <bof3/story/scenarios/scenario.hpp>

#include <array>

namespace bof3::story {
namespace {

constexpr u16 kFxFirePaletteId = 0x0Cu;
constexpr u16 kFxPedestalPaletteId = 0x14u;
constexpr u16 kFxTrapPaletteId = 0x18u;
constexpr u16 kFxBeaconPaletteId = 0x1Cu;
constexpr u16 kFxSealPaletteId = 0x20u;
constexpr u32 kXaTimeskip = 2u;
// Authentic retail BGM/SFX cues from scena02..scena07
constexpr u32 kSfxCatacombsSeal = 3u;
constexpr u32 kSfxTowerTrap = 5u;
constexpr u32 kSfxLighthouseBeacon = 9u;
constexpr u32 kSfxAngelDoorOpen = 10u;
constexpr Bgm kBgmMomoTowerEntry = static_cast<Bgm>(0x3Fu);
constexpr Bgm kBgmAngelGarrFight = static_cast<Bgm>(0x5Eu);
constexpr Bgm kBgmAngelTimeskip = static_cast<Bgm>(0x63u);

[[nodiscard]] ScenarioProgram MakeTableChapter(StrView slug, const ScenarioTableSpec& table) {
    return ScenarioProgram{
        .scenario_id = Id(table.chapter),
        .name = Str{slug},
        .initial_bgm = table.bgm,
        .initial_party = table.initial_party,
        .beats = {table.beats.begin(), table.beats.end()},
    };
}

constexpr std::array<ScenarioBeatSpec, 6u> kMcNeilManorBeats{{
    {
        .step = 1u,
        .trigger_area = Area::McNeilManorArea,
        .trigger = {54u, 82u},
        .completion_flag = StoryFlag::ManorApproach,
        .message_id = 54u,
        .warp_area = Area::McNeilManorCourtyard,
        .warp = {49u, 75u},
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::McNeilManor,
        .alt_trigger_area = Area::McNeilManorCourtyard,
        .trigger = {60u, 26u},
        .completion_flag = StoryFlag::AmalgamDefeated,
        .message_id = 41u,
        .battle = Encounter::Amalgam,
        .warp_area = Area::McNeilVillage,
        .warp = {32u, 22u},
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::CedarWoodsBalioSunder,
        .alt_trigger_area = Area::McNeilManorRoof,
        .trigger = {27u, 20u},
        .completion_flag = StoryFlag::BalioSunderAmbush,
        .secondary_flag = StoryFlag::ReiTeepoSplit,
        .message_id = 56u,
        .battle = Encounter::BalioSunderCapture,
        .warp_area = Area::CedarWoodsBunyan,
        .warp = {79u, 26u},
        .party_preset = PartyPreset::RyuSolo,
        .palette_id = kFxFirePaletteId,
        .shake_camera = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::CedarWoodsBunyan,
        .trigger = {50u, 18u},
        .completion_flag = StoryFlag::BunyanRecovered,
        .message_id = 19u,
        .warp_area = Area::WyndiaWorldMap,
        .warp = {40u, 53u},
        .advance_to = Chapter::Wyndia,
        .fade_out = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 5u,
        .trigger_area = Area::McNeilManorCourtyard,
        .trigger = {7u, 14u},
        .completion_flag = kStoryFlagExt.manor_rocky_defeated,
        .battle = kStoryEncounter.rocky,
        .warp_area = Area::McNeilManorCourtyard,
        .warp = {52u, 8u},
        .trigger_w = 2u,
        .trigger_h = 2u,
    },
    {
        .step = 6u,
        .trigger_area = Area::McNeilManor,
        .trigger = {64u, 39u},
        .completion_flag = kStoryFlagExt.manor_pooch_defeated,
        .message_id = 127u,
        .battle = kStoryEncounter.pooch,
        .trigger_w = 2u,
        .trigger_h = 2u,
    },
}};
constexpr ScenarioTableSpec kMcNeilManorTable{
    .chapter = Chapter::McNeilManor,
    .bgm = Bgm::McNeilManor,
    .beats = kMcNeilManorBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kWyndiaBeats{{
    {
        .step = 1u,
        .trigger_area = Area::WyndiaCastleBasement,
        .alt_trigger_area = Area::WyndiaCastle,
        .trigger = {35u, 45u},
        .completion_flag = StoryFlag::CastleEscaped,
        .message_id = 32u,
        .warp_area = Area::WyndiaCastle,
        .warp = {41u, 39u},
        .party_preset = PartyPreset::RyuNina,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::WyndiaLower,
        .trigger = {24u, 32u},
        .completion_flag = StoryFlag::HideSeekCleared,
        .message_id = 47u,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::WyndianCatacombs,
        .trigger = {16u, 24u},
        .completion_flag = StoryFlag::CatacombsCleared,
        .message_id = 18u,
        .warp_area = Area::WyndiaBasementTeleporter,
        .warp = {8u, 8u},
        .palette_id = kFxPedestalPaletteId,
        .sfx_raw_id = kSfxCatacombsSeal,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::MountBoumoreFirst,
        .alt_trigger_area = Area::MountBoumoreSecond,
        .trigger = {28u, 22u},
        .completion_flag = StoryFlag::BoumoreCrossed,
        .message_id = 17u,
        .battle = Encounter::BalioSunderRescue,
        .warp_area = Area::MomoTowerOutside,
        .warp = {30u, 36u},
        .advance_to = Chapter::MomoTower,
        .shake_camera = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
}};
// #4100 Wyndia Castle Scene_SetupParty recovery polarity: Ryu starts solo before
// CastleEscaped and recovers Ryu+Nina on Beat 1 completion.
constexpr ScenarioTableSpec kWyndiaTable{
    .chapter = Chapter::Wyndia,
    .bgm = Bgm::Wyndia,
    .initial_party = PartyPreset::RyuSolo,
    .beats = kWyndiaBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kMomoTowerBeats{{
    {
        .step = 1u,
        .trigger_area = Area::MomoTowerFirstFloor,
        .alt_trigger_area = Area::MomoTowerOutside,
        .trigger = {42u, 33u},
        .completion_flag = StoryFlag::TowerEntered,
        .message_id = 38u,
        .party_preset = PartyPreset::RyuNinaMomo,
        .palette_id = kFxTrapPaletteId,
        .bgm_on_enter = kBgmMomoTowerEntry,
        .sfx_raw_id = kSfxTowerTrap,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::MomoTowerTop,
        .trigger = {20u, 14u},
        .completion_flag = StoryFlag::RocketLaunched,
        .warp_area = Area::RocketLanding,
        .warp = {14u, 16u},
        .sfx = Sfx::RocketLaunch,
        .shake_camera = true,
        .fade_out = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::Dump,
        .trigger = {34u, 28u},
        .completion_flag = StoryFlag::MutantDefeated,
        .message_id = 11u,
        .battle = Encounter::Mutant,
        .warp_area = Area::Plant,
        .warp = {68u, 33u},
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::Plant,
        .trigger = {68u, 33u},
        .completion_flag = StoryFlag::PecoBorn,
        .message_id = 75u,
        .warp_area = Area::ContestOuter,
        .warp = {40u, 60u},
        .party_preset = PartyPreset::WithPeco,
        .advance_to = Chapter::Contest,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
}};
constexpr ScenarioTableSpec kMomoTowerTable{
    .chapter = Chapter::MomoTower,
    .bgm = Bgm::MomoTower,
    .beats = kMomoTowerBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kContestBeats{{
    {
        .step = 1u,
        .trigger_area = Area::ContestOuter,
        .alt_trigger_area = Area::ContestFirstFight,
        .trigger = {72u, 7u},
        .completion_flag = StoryFlag::PrelimsCleared,
        .message_id = 30u,
        .battle = Encounter::ContestPrelim,
        .warp_area = Area::ContestFirstFight,
        .warp = {72u, 7u},
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::ContestEmitaiFight,
        .trigger = {53u, 7u},
        .completion_flag = StoryFlag::EmitaiDefeated,
        .message_id = 32u,
        .battle = Encounter::ContestEmitai,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::ContestGarrFight,
        .trigger = {40u, 20u},
        .completion_flag = StoryFlag::GarrJoined,
        .message_id = 34u,
        .battle = Encounter::ContestGarr,
        .warp_area = Area::MaekyssGorge,
        .warp = {29u, 52u},
        .party_preset = PartyPreset::WithGarr,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::MaekyssGorge,
        .trigger = {29u, 52u},
        .completion_flag = StoryFlag::StallionDefeated,
        .battle = Encounter::Stallion,
        .warp_area = Area::RhapalaEntrance,
        .warp = {44u, 82u},
        .advance_to = Chapter::Rhapala,
        .shake_camera = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
}};
constexpr ScenarioTableSpec kContestTable{
    .chapter = Chapter::Contest,
    .bgm = Bgm::Contest,
    .beats = kContestBeats,
};

constexpr std::array<ScenarioBeatSpec, 5u> kRhapalaBeats{{
    {
        .step = 1u,
        .trigger_area = Area::BeydTraining,
        .alt_trigger_area = Area::RhapalaEntrance,
        .trigger = {14u, 60u},
        .completion_flag = StoryFlag::BeydCleared,
        .message_id = 8u,
        .battle = Encounter::BeydZigDuel,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::LighthouseInside,
        .trigger = {22u, 18u},
        .completion_flag = StoryFlag::BeaconLit,
        .message_id = 26u,
        .palette_id = kFxBeaconPaletteId,
        .sfx_raw_id = kSfxLighthouseBeacon,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::LighthouseInside,
        .trigger = {22u, 10u},
        .completion_flag = StoryFlag::GazerDefeated,
        .message_id = 27u,
        .battle = Encounter::Gazer,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::MountZubloGisshan,
        .trigger = {16u, 32u},
        .completion_flag = StoryFlag::ZubloCleared,
        .battle = Encounter::Gisshan,
        .warp_area = Area::UrkanTapa,
        .warp = {52u, 20u},
        .advance_to = Chapter::AngelTower,
        .shake_camera = true,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 5u,
        .trigger_area = Area::MaekyssGorge,
        .trigger = {32u, 24u},
        .completion_flag = kStoryFlagExt.maekyss_bully_defeated,
        .battle = kStoryEncounter.bully_trio,
        .trigger_w = 2u,
        .trigger_h = 2u,
    },
}};
constexpr ScenarioTableSpec kRhapalaTable{
    .chapter = Chapter::Rhapala,
    .bgm = Bgm::Rhapala,
    .beats = kRhapalaBeats,
};

constexpr std::array<ScenarioBeatSpec, 4u> kAngelTowerBeats{{
    {
        .step = 1u,
        .trigger_area = Area::UrkanTapa,
        .trigger = {52u, 20u},
        .completion_flag = StoryFlag::UrkanCleared,
        .message_id = 16u,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 2u,
        .trigger_area = Area::TidalCavesInner,
        .alt_trigger_area = Area::TidalCavesInnerTidal,
        .trigger = {24u, 18u},
        .completion_flag = StoryFlag::DolphinDefeated,
        .battle = Encounter::Dolphin,
        .warp_area = Area::TidalCavesInnerTidal,
        .warp = {24u, 30u},
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 3u,
        .trigger_area = Area::AngelTowerLower,
        .trigger = {30u, 24u},
        .completion_flag = StoryFlag::TowerDoorOpened,
        .message_id = 16u,
        .warp_area = Area::AngelTowerGarrFight,
        .warp = {37u, 28u},
        .palette_id = kFxSealPaletteId,
        .sfx_raw_id = kSfxAngelDoorOpen,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
    {
        .step = 4u,
        .trigger_area = Area::AngelTowerGarrFight,
        .trigger = {37u, 28u},
        .completion_flag = StoryFlag::ChildhoodComplete,
        .battle = Encounter::GarrAngelTower,
        .warp_area = Area::DaunaMineGarr,
        .warp = {144u, 85u},
        .party_preset = PartyPreset::RyuSolo,
        .xa_id = kXaTimeskip,
        .advance_to = Chapter::AdultTimeskip,
        .shake_camera = true,
        .fade_out = true,
        .bgm_on_enter = kBgmAngelGarrFight,
        .bgm_on_complete = kBgmAngelTimeskip,
        .trigger_w = 3u,
        .trigger_h = 3u,
    },
}};
constexpr ScenarioTableSpec kAngelTowerTable{
    .chapter = Chapter::AngelTower,
    .bgm = Bgm::AngelTower,
    .beats = kAngelTowerBeats,
};

} // namespace

ScenarioProgram MakeMcNeilManorChapter() {
    return MakeTableChapter("scena02", kMcNeilManorTable);
}
ScenarioProgram MakeWyndiaChapter() {
    return MakeTableChapter("scena03", kWyndiaTable);
}
ScenarioProgram MakeMomoTowerChapter() {
    return MakeTableChapter("scena04", kMomoTowerTable);
}
ScenarioProgram MakeContestChapter() {
    return MakeTableChapter("scena05", kContestTable);
}
ScenarioProgram MakeRhapalaChapter() {
    return MakeTableChapter("scena06", kRhapalaTable);
}
ScenarioProgram MakeAngelTowerChapter() {
    return MakeTableChapter("scena07", kAngelTowerTable);
}

void RegisterChildhoodScenarios(ProgramRegistry<ScenarioProgram>& registry) {
    const std::array<ScenarioProgram, kChildhoodScenarioCount> programs{{
        MakeMcNeilManorChapter(),
        MakeWyndiaChapter(),
        MakeMomoTowerChapter(),
        MakeContestChapter(),
        MakeRhapalaChapter(),
        MakeAngelTowerChapter(),
    }};
    for (const auto& prog : programs) {
        registry.Register(prog.scenario_id, prog.name, prog);
    }
}

} // namespace bof3::story
