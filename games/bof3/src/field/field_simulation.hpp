#pragma once

#include "camera/orbit_camera.hpp"
#include "party/party_field.hpp"

#include <bof3/content.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/woods_triggers.hpp>
#include <bof3/world.hpp>

#include <limits>
#include <vector>

namespace bof3 {

using namespace core;

struct FieldPlacementRef {
    u32 placement_id = 0u;
    PlacementKind kind = PlacementKind::Actor;
    Opt<usize> message_index{};
    u32 store_index = 0u;
    u32 inn_cost = 0u;
    bool blocks_walk = false;
    bool pushable = false;
    bool locked = false;
    u64 closed_texture_id = 0u;
    u64 opened_texture_id = 0u;
};

struct FieldState {
    u32 active_area_index = std::numeric_limits<u32>::max();
    u32 active_music_track = 0u;
    u32 active_encounter_rate = 0u;
    f32 encounter_step_accum = 0.0f;
    f32 encounter_threshold = 8.0f;
    u32 step_count = 0u;
    u32 push_cooldown_ticks = 0u;
    u32 interact_cooldown_ticks = 0u;
    u32 portal_cooldown_ticks = 0u;
    bool encounter_pending = false;
    bool on_ladder = false;
    MineTriggers mine_triggers{};
    WoodsTriggers woods_triggers{};
    std::vector<entt::entity> area_entities{};

    void ResetArea() noexcept {
        active_music_track = 0u;
        active_encounter_rate = 0u;
        encounter_step_accum = 0.0f;
        step_count = 0u;
        push_cooldown_ticks = 0u;
        interact_cooldown_ticks = 0u;
        portal_cooldown_ticks = 4u;
        encounter_pending = false;
        on_ladder = false;
    }
};

struct FieldStepResult {
    bool moved = false;
    bool dashed = false;
    bool climbed_ladder = false;
    bool pushed_block = false;
    bool opened_chest = false;
    bool interacted = false;
    bool shop_opened = false;
    bool inn_rested = false;
    bool portal_entered = false;
    bool battle_started = false;
    bool music_changed = false;
    bool leader_cycled = false;
    bool story_trigger_hit = false;
    u32 triggered_scene = 0u;
    PersonalActionOutcome personal_action{};
};

// Destroys previously spawned area entities without disturbing the party roster.
void ClearAreaEntities(sim::SimWorld& world, FieldState& state);

// Spawns NPCs, chests, portals, shops, inns, and props for the active area placements.
usize SpawnAreaEntities(sim::SimWorld& world, FieldState& state, const FieldMap& area, const FieldStory& story,
                        u32 area_index);

// Queries cell walkmesh flags safely; out-of-bounds coordinates return CellFlags::Blocked.
[[nodiscard]] CellFlags SampleCellFlags(const FieldMap& area, i32 cell_x, i32 cell_z) noexcept;

// Checks whether moving from `from_xz` to `to_xz` is permitted by walkmesh flags,
// split layers, ledges, ladder entry facing, and continuous terrain step height.
[[nodiscard]] bool CanStepWalkmesh(const FieldMap& area, Vec2 from_xz, Vec2 to_xz, u8 facing_direction,
                                   bool& out_ladder) noexcept;

// Advances camera-relative movement, collision, pushable blocks, chests, NPC talk,
// shops, inns, portals, music zones, random encounters, leader cycling, and personal actions.
FieldStepResult StepField(sim::SimWorld& world, GameContext& ctx, OrbitCamera& camera, FieldState& state,
                          const FieldMap& area, f64 dt);

} // namespace bof3
