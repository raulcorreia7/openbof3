#pragma once

#include <bof3/content.hpp>
#include <bof3/field_worldmap.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>

namespace bof3 {

struct SceneDispatch;

enum class FieldEvent : u8 {
    None,
    Battle,
    Shop,
    Warp,
    Inn,
    Camp,
    Talk,
    Scenario,
    Gene,
    Master,
    Skills,
    PartyStation,
    BattleSpawner,
    BossSpawner,
    ActivityPortal,
    ChapterPortal
};

struct TerrainTile {
    std::array<f32, 4> corners{};
    Vec4 tint{};
    u16 texture = 0;
};

struct ActiveLadder {
    Vec3 from{};
    Vec3 to{};
    f32 progress = 0.0f;
    f32 duration = 0.35f;
    bool active = false;
};

struct ActiveJump {
    Vec3 from{};
    Vec3 to{};
    f32 progress = 0.0f;
    f32 duration = 0.22f;
    f32 arc_height = 0.55f;
    bool active = false;
};

struct FieldPopup {
    Str text;
    Vec3 world_pos{};
    f32 timer = 0.0f;
    f32 duration = 0.9f;
    Vec4 color{1.0f, 0.88f, 0.45f, 1.0f};
};

struct FollowerMotion {
    Vec3 prev_pos{};
    Vec2 facing{0.0f, 1.0f};
    f32 stride = 0.0f;
    bool moving = false;
};

struct BattleAnchorCache {
    bool valid = false;
    Vec2 query_xz{};
    f32 yaw_rad = 0.0f;
    f32 dx = 0.0f;
    Vec3 origin{};
};

struct FieldSurface {
    std::array<Vec2, 4> corners{};
    Vec4 tint{};
    f32 depth = 0.0f;
    u32 texture = 0;
    engine::sim::BlendMode blend = engine::sim::BlendMode::Alpha;
};

struct Exploration {
    AreaDef map;
    const FieldMap* data = nullptr;
    Vec2 origin{};
    FieldStory story;
    bool has_return = false;
    bool return_to_previous = false;
    Str destination;
    Vec2 destination_position{};
    usize message_index = 0;
    Opt<u32> action_index;
    Opt<u32> gene;
    Opt<f32> trigger_x;
    Opt<Vec2> trigger_pos;
    Opt<ScenarioTarget> trigger_scene;
    Opt<u32> service_id;
    Str target_activity;
    Opt<u32> target_chapter;
    u32 target_sequence = 0;
    Str spawner_mode;
    std::vector<u8> fired_mod_triggers;
    bool mod_trigger_warp = false;
    Str message;
    std::vector<TerrainTile> terrain;
    std::vector<CellFlags> active_cell_flags;
    std::vector<std::array<f32, 4>> active_corner_heights;
    std::vector<Vec2> solid_blockers;
    std::vector<FieldPopup> popups;
    std::vector<FollowerMotion> follower_motion;
    std::vector<engine::sim::AudioTrigger> pending_audio;
    Opt<engine::sim::RumbleRequest> pending_rumble;
    engine::sim::RenderImage atlas{};
    CameraRig camera;
    PartyFollowerChain trail;
    EncounterZone encounters;
    engine::core::RngHub rng{};
    Vec3 facing{0.0f, 0.0f, 1.0f};
    f32 stride = 0.0f;
    f32 message_timer = 0.0f;
    f32 burst_timer = 0.0f;
    Vec2 burst{};
    ActiveLadder ladder{};
    ActiveJump jump{};
    bool on_lifted_layer = false;
    f32 hazard_cooldown = 0.0f;
    u32 hazard_hits = 0u;
    bool walking = false;
    bool preview = false;
    mutable BattleAnchorCache battle_anchor{};
};

[[nodiscard]] bool enter_field(Exploration& field, engine::sim::SimWorld& world, FieldArea& area,
                               const PartyRoster& roster, const FieldMap& data, bool restore_position = false,
                               Opt<Vec2> destination = std::nullopt, const FieldStory& story = {},
                               const SceneDispatch* dispatch = nullptr);
[[nodiscard]] FieldEvent step_field(Exploration& field, engine::sim::SimWorld& world, FieldArea& area,
                                    PartyRoster& roster, Inventory& inventory, const engine::sim::InputSnapshot& input,
                                    f32 dt, const ItemCatalog* items = nullptr, const FieldStory& story = {},
                                    const SceneDispatch* dispatch = nullptr);
enum class FieldView : u8 { Play, Dialogue, Awakening, Background };

// Return the projected scene anchor so scene actors and overlays share one camera.
Vec2 draw_field(const Exploration& field, engine::sim::SimWorld& world, const FieldArea& area,
                const PartyRoster& roster, engine::sim::RenderFrameOutput& frame, ViewportRect viewport,
                FieldView mode = FieldView::Play, f64 elapsed_seconds = 0.0, f32 alpha = 1.0f,
                Span<const engine::sim::RenderImage> ui_art = {});

} // namespace bof3
