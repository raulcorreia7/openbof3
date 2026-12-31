#include "games/bof3/bridge/scene/biome_lighting.hpp"

#include <array>

namespace bof3::bridge {
namespace {

// PresentationPhase values matching client renderer contracts.
constexpr u8 kPhaseOverworld = 0u;
constexpr u8 kPhaseBattle = 2u;
constexpr u8 kPhaseCasting = 3u;
constexpr u8 kPhaseCamp = 4u;

constexpr u8 kWeatherDust = 5u;
constexpr f32 kDesertDustIntensity = 0.30f;
constexpr f32 kInteriorBattleMinZ = 0.22f;
constexpr f32 kExteriorBattleMinZ = 0.24f;

// Profiles tune the color of the existing fill and key. A room's light atlas never
// grants it a sun cascade, even when it shares fixtures with an outdoor screen.
constexpr auto kProfiles = std::to_array<BiomeLightingProfile>({
    {BiomeFamily::Conservative},
    {BiomeFamily::OpenField, {1.00f, 1.00f, 1.00f, 1.0f}, {1.02f, 1.00f, 0.98f, 1.0f}, 0.84f},
    {BiomeFamily::ForestCanopy, {0.99f, 1.01f, 0.98f, 1.0f}, {1.02f, 1.01f, 0.97f, 1.0f}, 0.86f},
    {BiomeFamily::TownAndRoad, {1.00f, 1.00f, 0.99f, 1.0f}, {1.02f, 1.00f, 0.98f, 1.0f}, 0.82f},
    {BiomeFamily::CampHearth, {1.02f, 0.99f, 0.96f, 1.0f}, {1.03f, 0.99f, 0.96f, 1.0f}, 0.74f},
    {BiomeFamily::CoastalWater, {0.99f, 1.01f, 1.02f, 1.0f}, {1.01f, 1.00f, 1.00f, 1.0f}, 0.80f},
    {BiomeFamily::TidalCave, {0.98f, 1.00f, 1.02f, 1.0f}, {0.99f, 1.00f, 1.01f, 1.0f}, 0.82f},
    {BiomeFamily::DaunaMine, {0.98f, 0.99f, 1.01f, 1.0f}, {0.99f, 1.00f, 1.01f, 1.0f}, 0.82f},
    {BiomeFamily::AngelTower, {1.05f, 1.06f, 1.07f, 1.0f}, {1.00f, 1.00f, 1.00f, 1.0f}, 0.82f},
    {BiomeFamily::ManorCorridor, {0.99f, 0.98f, 0.99f, 1.0f}, {1.01f, 0.99f, 0.97f, 1.0f}, 0.78f},
    {BiomeFamily::FactoryPlant, {0.99f, 1.00f, 1.01f, 1.0f}, {1.00f, 1.01f, 1.02f, 1.0f}, 0.82f},
    {BiomeFamily::MyriaStation, {0.98f, 0.99f, 1.01f, 1.0f}, {1.00f, 1.00f, 1.01f, 1.0f}, 0.82f},
    {BiomeFamily::AridVolcanic, {1.02f, 1.00f, 0.97f, 1.0f}, {1.03f, 1.00f, 0.96f, 1.0f}, 0.84f},
    {BiomeFamily::WorldMap, {1.00f, 1.00f, 1.00f, 1.0f}, {1.01f, 1.00f, 0.99f, 1.0f}, 0.84f},
    {BiomeFamily::IndoorBossArena, {0.99f, 0.99f, 1.00f, 1.0f}, {1.00f, 1.00f, 1.00f, 1.0f}, 0.82f},
    {BiomeFamily::OutdoorBossArena, {1.00f, 1.00f, 1.00f, 1.0f}, {1.02f, 1.00f, 0.98f, 1.0f}, 0.82f},
});
static_assert([] {
    for (core::usize i = 0; i < kProfiles.size(); ++i) {
        if (static_cast<core::usize>(kProfiles[i].family) != i) return false;
    }
    return true;
}());

constexpr auto kAtlasFamilies = [] {
    std::array<BiomeFamily, SceneAtlasCount> families{};
    families[SceneAtlasAngelTower] = BiomeFamily::AngelTower;
    families[SceneAtlasManor] = BiomeFamily::ManorCorridor;
    families[SceneAtlasPlant] = BiomeFamily::FactoryPlant;
    families[SceneAtlasWhelp] = BiomeFamily::DaunaMine;
    families[SceneAtlasTidal] = BiomeFamily::TidalCave;
    families[SceneAtlasBridge] = BiomeFamily::CoastalWater;
    for (auto id : {SceneAtlasStation, SceneAtlasLock, SceneAtlasRelay, SceneAtlasSanctuary})
        families[id] = BiomeFamily::MyriaStation;
    for (auto id : {SceneAtlasVolcano, SceneAtlasMagma, SceneAtlasForge}) families[id] = BiomeFamily::AridVolcanic;
    for (auto id : {
             SceneAtlasCamp,
             SceneAtlasHearth,
             SceneAtlasOilLamp,
             SceneAtlasWyndia,
             SceneAtlasTableLights,
             SceneAtlasMarket,
         })
        families[id] = BiomeFamily::TownAndRoad;
    return families;
}();

constexpr auto kRegionFamilies = [] {
    std::array<BiomeFamily, SceneOutdoorBattle + 1u> families{};
    families[SceneMine] = BiomeFamily::DaunaMine;
    families[SceneWoods] = BiomeFamily::ForestCanopy;
    families[SceneRoad] = BiomeFamily::TownAndRoad;
    families[SceneCamp] = BiomeFamily::CampHearth;
    families[SceneWater] = BiomeFamily::CoastalWater;
    families[SceneDesert] = BiomeFamily::AridVolcanic;
    families[SceneMap] = BiomeFamily::WorldMap;
    families[SceneOutdoor] = BiomeFamily::OpenField;
    families[SceneBattle] = BiomeFamily::IndoorBossArena;
    families[SceneOutdoorBattle] = BiomeFamily::OutdoorBossArena;
    return families;
}();

[[nodiscard]] BiomeFamily ResolveFamily(const FieldEnvironment& field) noexcept {
    const auto region = field.region;
    const auto atlas =
        field.light_atlas < kAtlasFamilies.size() ? kAtlasFamilies[field.light_atlas] : BiomeFamily::Conservative;
    // Outdoor tidal surfaces share the cave atlas. Camp and map palettes take
    // precedence over fixtures left over from the previous field.
    if (atlas == BiomeFamily::Conservative || region == SceneMap || region == SceneCamp || region == SceneWoods ||
        region == SceneDesert || (region == SceneWater && atlas == BiomeFamily::TidalCave)) {
        return region < kRegionFamilies.size() ? kRegionFamilies[region] : BiomeFamily::Conservative;
    }
    return atlas;
}

} // namespace

BiomeLightingProfile ResolveBiomeLightingProfile(const FieldEnvironment& field) noexcept {
    const auto region = field.region;
    const bool battle = region == SceneBattle || region == SceneOutdoorBattle;
    const bool casting = (field.battle_visual_flags & SceneBattleVisSpellActive) != 0u;
    auto out = kProfiles[static_cast<core::usize>(ResolveFamily(field))];
    out.interior = !psx::ReceivesSunlight(region);
    if (battle) {
        out.phase = casting ? kPhaseCasting : kPhaseBattle;
        // A positive Z component keeps a raised silhouette on its support plane.
        out.sun_min_z = out.interior ? kInteriorBattleMinZ : kExteriorBattleMinZ;
    } else if (region == SceneMap) {
        out.phase = kPhaseOverworld;
    } else if (region == SceneCamp) {
        out.phase = kPhaseCamp;
    } else if (region == SceneDesert) {
        out.weather_kind = kWeatherDust;
        out.weather_intensity = kDesertDustIntensity;
    }
    return out;
}

} // namespace bof3::bridge
