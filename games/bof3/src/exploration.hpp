#pragma once

#include <bof3/field_worldmap.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>

namespace bof3 {

enum class FieldEvent : u8 { None, Battle, Shop, Warp, Inn, Camp };

struct TerrainTile {
    std::array<f32, 4> corners{};
    Vec4 tint{};
    u16 texture = 0;
};

struct Exploration {
    AreaDef map;
    std::vector<TerrainTile> terrain;
    engine::sim::RenderImage atlas{};
    CameraRig camera;
    PartyFollowerChain trail;
    EncounterZone encounters;
    engine::core::RngHub rng{};
    Vec3 facing{0.0f, 0.0f, 1.0f};
    f32 stride = 0.0f;
    f32 clock = 0.0f;
    f32 found_timer = 0.0f;
    bool walking = false;
    bool preview = false;
};

[[nodiscard]] bool enter_field(Exploration& field, engine::sim::SimWorld& world, FieldArea& area,
                               const PartyRoster& roster, const engine::sim::AreaGridPayload& data,
                               bool restore_position = false);
[[nodiscard]] FieldEvent step_field(Exploration& field, engine::sim::SimWorld& world, FieldArea& area,
                                    PartyRoster& roster, Inventory& inventory, const engine::sim::InputSnapshot& input,
                                    f32 dt);
void draw_field(const Exploration& field, engine::sim::SimWorld& world, const FieldArea& area,
                const PartyRoster& roster, engine::sim::RenderFrameOutput& frame, ViewportRect viewport);

} // namespace bof3
