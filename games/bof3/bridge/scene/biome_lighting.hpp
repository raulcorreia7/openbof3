#pragma once

#include <engine/core/scalars.hpp>

#include "gpu/scene.h"

#include <sdk/game_api.hpp>

namespace bof3::bridge {

using ::core::f32;
using ::core::u8;

enum class BiomeFamily : u8 {
    Conservative = 0u,
    OpenField,
    ForestCanopy,
    TownAndRoad,
    CampHearth,
    CoastalWater,
    TidalCave,
    DaunaMine,
    AngelTower,
    ManorCorridor,
    FactoryPlant,
    MyriaStation,
    AridVolcanic,
    WorldMap,
    IndoorBossArena,
    OutdoorBossArena,
};

struct BiomeLightingProfile {
    BiomeFamily family = BiomeFamily::Conservative;
    sdk::ColorRGBA ambient{1.00f, 1.00f, 1.00f, 1.0f};
    sdk::ColorRGBA sun{1.00f, 1.00f, 1.00f, 1.0f};
    f32 sun_elevation = 0.82f;
    f32 sun_min_z = -1.0f;
    u8 weather_kind = 0u;
    f32 weather_intensity = 0.0f;
    u8 phase = 1u; // PresentationPhase: Overworld=0, Field=1, Battle=2, Casting=3, Camp=4, Menu=5, Fishing=8.
    bool interior = true;
};

[[nodiscard]] BiomeLightingProfile ResolveBiomeLightingProfile(const FieldEnvironment& field) noexcept;

} // namespace bof3::bridge
