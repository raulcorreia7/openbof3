#pragma once

// Complete Slice 2 Field, Camera, Actors, Camp & World Map Systems (RW-11..19, RW-34, RW-44).
// Zero legacy deps (ZERO sdk_content_retail, ZERO game_legacy.{dll,so,dylib}, ZERO SDL3).
// Zero console/retail limits in code (unlimited areas, followers, actors, world map nodes/DLC islands).

#include <bof3/rpg_systems.hpp>
#include <engine/core/rng.hpp>
#include <engine/sim/physics.hpp>

#include <ankerl/unordered_dense.h>
#include <deque>
#include <vector>

namespace bof3 {

inline constexpr StrId kPipeFieldAction = "bof3.field_action"_id;
inline constexpr StrId kPipeCameraFov = "bof3.camera_fov_mod"_id;
inline constexpr StrId kPipeEncounterRoll = "bof3.encounter_roll"_id;

// --- RW-11: Area Registry & Portals ---

struct AreaPortal {
    StrId portal_id;
    Vec3 trigger_pos{0.0f};
    f32 trigger_radius = 1.5f;
    Str dest_area_id;
    Vec3 dest_spawn{0.0f};
};

struct AreaDef {
    Str area_id;
    u32 width = 32;
    u32 height = 32;
    std::vector<AreaPortal> portals;
    std::vector<u8> walkmesh_cells; // 0 = walkable, 1 = blocked
};

struct AreaRegistry {
    ankerl::unordered_dense::map<Str, AreaDef> areas;

    void register_area(AreaDef def);
    void sync_custom_areas_from_prototypes(const engine::sim::PrototypeDb& prototypes);
    [[nodiscard]] const AreaDef* find(StrView area_id) const noexcept;
};

[[nodiscard]] bool warp_to_area(engine::sim::SimWorld& world, const AreaRegistry& registry, FieldArea& state,
                                const PartyRoster& roster, StrView dest_area_id, Vec3 spawn_pos);

// --- RW-12: Walkmesh, Ladders & Climbing ---

struct LadderVolume {
    Vec3 base_pos{0.0f};
    f32 height = 4.0f;
    f32 radius = 1.0f;
};

struct LadderClimbState {
    bool climbing = false;
    usize ladder_index = 0;
    f32 progress_y = 0.0f;
};

[[nodiscard]] bool is_cell_walkable(const AreaDef& area, u32 cx, u32 cz) noexcept;
void step_ladder_climb(Vec3& actor_pos, LadderClimbState& state, Span<const LadderVolume> ladders, f32 vertical_input,
                       f32 dt) noexcept;

// --- RW-13: Party Leader & Uncapped Follower Chain ---

struct PartyFollowerChain {
    std::deque<Vec3> breadcrumbs;
    usize spacing_steps = 4u;
    usize max_breadcrumbs = 256u;
};

void record_leader_breadcrumb(PartyFollowerChain& chain, Vec3 leader_pos);
void update_follower_chain(engine::sim::SimWorld& world, const PartyRoster& roster, const PartyFollowerChain& chain);
[[nodiscard]] bool party_can_switch_leader(const PartyRoster& roster, bool climbing, bool jumping,
                                           bool dialogue_or_scene_locked) noexcept;
[[nodiscard]] bool switch_party_leader(PartyRoster& roster, usize new_leader_index);

// --- RW-14: Personal Field Actions ---

enum class FieldActionKind : u8 {
    Slash = 0, // Ryu
    Bash,      // Peco
    Push,      // Garr
    Picklock,  // Rei
    Cannon,    // Momo
    Glide,     // Nina
    Roll,
    Dash,
};

enum class TargetKind : u8 {
    Bush = 0,
    Tree,
    HeavyRock,
    LockedDoor,
    CrackedWall,
    Switch,
    Crate,
};

struct FieldActionTarget {
    StrId id;
    TargetKind kind = TargetKind::Bush;
    Vec3 position{0.0f};
    bool activated = false;
    bool destroyed = false;
};

struct FieldActionContext {
    FieldActionKind action = FieldActionKind::Slash;
    FieldActionTarget* target = nullptr;
    bool succeeded = false;
    Vec3 direction{1, 0, 0};
};

[[nodiscard]] bool execute_field_action(engine::sim::SimWorld& world, FieldActionKind action, FieldActionTarget& target,
                                        Vec3 direction = {1, 0, 0});

// --- RW-15: 120+ fps Widescreen Camera ---

struct ViewportRect {
    u32 width = 1920;
    u32 height = 1080;
};

struct CameraRig {
    Vec3 position{0.0f, 8.0f, -10.0f};
    Vec3 prev_position{0.0f, 8.0f, -10.0f};
    Vec3 target{0.0f};
    f32 yaw_rad = 0.0f;
    f32 pitch_rad = 0.55f;
    f32 distance = 12.0f;
    f32 base_vfov_deg = 50.0f;
    bool encounter_zoom = false;
    bool teleported = false;
    f32 visual_yaw_rad = 0.0f;
    f32 shake_intensity = 0.0f;
    f32 shake_timer = 0.0f;
    f32 shake_phase = 0.0f;
    Vec2 shake_offset{0.0f, 0.0f};
    f32 encounter_zoom_t = 0.0f;
};

struct CameraFrameResult {
    f32 aspect = 16.0f / 9.0f;
    f32 vfov_deg = 50.0f;
    f32 hfov_deg = 80.0f;
    f32 visible_world_width = 0.0f;
    f32 visible_world_height = 0.0f;
    Vec3 interpolated_pos{0.0f};
};

void step_camera_rig(CameraRig& rig, Vec3 follow_target, f32 yaw_delta, f32 zoom_delta, bool cut_snap, f32 dt) noexcept;
[[nodiscard]] CameraFrameResult compute_camera_framing(engine::sim::SimWorld& world, const CameraRig& rig,
                                                       ViewportRect viewport, f32 alpha, f32 min_world_span = 8.0f);

// --- RW-16: Encounter Zones & Formation Builder ---

struct EncounterZone {
    StrId zone_id;
    f32 danger_per_step = 0.15f;
    f32 danger_accum = 0.0f;
    std::vector<StrId> formations;
};

struct EncounterRollResult {
    bool triggered = false;
    StrId formation_id;
};

[[nodiscard]] f32 encounter_equipment_multiplier(const engine::sim::SimWorld& world, const PartyRoster& roster,
                                                 const ItemCatalog* items) noexcept;
[[nodiscard]] EncounterRollResult step_encounter_danger(engine::sim::SimWorld& world, EncounterZone& zone,
                                                        engine::core::RngHub& rng, f32 distance_walked);

// --- RW-17..19: Actors (Spawning, Locomotion & Interactions) ---

enum class LocomotionMode : u8 {
    Idle = 0,
    Walk,
    Wander,
    Pace,
    Route,
};

struct ActorLocomotion {
    LocomotionMode mode = LocomotionMode::Idle;
    f32 speed = 2.5f;
    f32 yaw_rad = 0.0f;
    std::vector<Vec3> waypoints;
    usize current_waypoint = 0;
    f32 timer = 0.0f;
    f32 pause_seconds = 0.0f;
    f32 pause_remaining = 0.0f;
    Vec3 anchor_pos{0.0f};
    f32 wander_radius = 2.5f;
    bool has_anchor = false;
    bool facing_override = false;
};

enum class InteractionKind : u8 {
    Talk = 0,
    PushBlock,
    Toss,
    Shatter,
    SearchSpot,
};

struct Interactable {
    StrId id;
    InteractionKind kind = InteractionKind::Talk;
    f32 radius = 2.0f;
    StrId proximity_se_id;
    i64 popup_value = 0;
    bool triggered = false;
};

struct InteractionResult {
    bool triggered = false;
    StrId emitted_se_id;
    i64 popup_value = 0;
    Vec3 pushed_delta{0.0f};
};

[[nodiscard]] entt::entity spawn_field_actor(engine::sim::SimWorld& world, StrView prefab_name, Vec3 pos,
                                             ActorLocomotion locomotion, Opt<Interactable> interactable = std::nullopt);
void step_actor_locomotion(engine::sim::SimWorld& world, f32 dt, const AreaDef* walkmesh = nullptr);
[[nodiscard]] entt::entity probe_interactable(const engine::sim::SimWorld& world, Vec3 actor_pos, Vec3 actor_forward,
                                              f32 max_distance = 2.5f);
[[nodiscard]] InteractionResult trigger_interaction(engine::sim::SimWorld& world, entt::entity target,
                                                    Vec3 push_direction);

// --- RW-34: Camp System ---

struct CampSession {
    bool active = false;
    Str return_area_id;
    Vec3 return_pos{0.0f};
    std::vector<StrId> talk_triggers_fired;
    Opt<SaveDiary> last_save;
};

void enter_camp(CampSession& camp, const FieldArea& area);
void camp_rest_and_talk(engine::sim::SimWorld& world, CampSession& camp, PartyRoster& roster, StrId talk_id);
void camp_save(const engine::sim::SimWorld& world, CampSession& camp, const FieldArea& area, const PartyRoster& roster,
               const Inventory& inv, const SkillInkBank& notes, const DragonGeneBank& genes);
void exit_camp(CampSession& camp, FieldArea& area);

// --- RW-44: World Map Graph ---

enum class WorldNodeKind : u8 {
    Town = 0,
    Dungeon,
    SecretSpot,
    Camp,
    FairyVillage,
    DlcIsland,
};

struct WorldMapNode {
    Str id;
    Str display_name;
    WorldNodeKind kind = WorldNodeKind::Town;
    Vec2 map_pos{0.0f, 0.0f};
    bool unlocked = true;
    bool discovered = true;
};

struct WorldMapGraph {
    ankerl::unordered_dense::map<Str, WorldMapNode> nodes;
    ankerl::unordered_dense::map<Str, std::vector<Str>> edges;
    Str current_node_id;

    void add_node(WorldMapNode node);
    void add_edge(StrView a, StrView b);
    void unlock_node(StrView id);
    [[nodiscard]] bool can_travel(StrView dest_id) const noexcept;
    [[nodiscard]] bool travel_to(StrView dest_id);
    [[nodiscard]] std::vector<Str> list_location_guide() const;
};

void register_field_pipelines(engine::sim::SimWorld& world);

} // namespace bof3
