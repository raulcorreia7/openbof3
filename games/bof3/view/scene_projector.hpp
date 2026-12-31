#pragma once

// Pure read-only Plane 4 Scene Projector.
// Projects const Plane 2 simulation snapshots + PrototypeCatalog + EnhancementPolicy
// into generic sdk::abi PODs (CameraView, SceneEnvironment, MeshDraw, SpriteDraw,
// DrawMeta, LocalLight, VfxCue) plus orthonormal MikkTSpace-style TBN tangents,
// tangent-space PBR materials (passive non-emissive Chrysm crystal sheen preserving
// vivid amethyst-violet hue; subtle reactive hue-locked Dragon Gene glow), unified
// SpriteComposition layers, and 60/120/144 Hz sub-tick interpolation.
// Zero sim mutation; zero GPU driver, Vulkan, OpenGL, SDL, or bof3-decomp calls.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/view/view_policy.hpp>
#include <engine/modding/sprite_extensions.hpp>

#include <vector>

namespace bof3::view {

struct ChrysmCrystalProp {
    u64 entity_id = 0u;
    sdk::Float3 position{0.0f, 0.0f, 0.0f};
    sdk::Float3 half_extents{0.55f, 1.15f, 0.55f};
    bool broken_shard = false;
    u64 albedo_tex_id = 0u;
    u64 normal_tex_id = 0u;
};

struct DragonGeneProp {
    u64 entity_id = 0u;
    u8 gene_id = 0u;
    sdk::Float3 position{0.0f, 0.0f, 0.0f};
    f32 radius = 0.40f;
    f32 reactivity = 0.75f; // [0..1] resonance/proximity drive
    u64 albedo_tex_id = 0u;
    u64 normal_tex_id = 0u;
};

struct SceneProjectionInput {
    sim_world::GamePhase phase = sim_world::GamePhase::Field;
    const data::PrototypeCatalog* catalog = nullptr;
    const sim_field::FieldEngine* field = nullptr;
    const sim_battle::BattleState* battle = nullptr;
    const sim_minigames::FishingState* fishing = nullptr;
    const modding::SpriteExtensionRegistry* sprite_extensions = nullptr;
    const SceneActorStateSnapshot* prev_snapshot = nullptr;
    const SceneActorStateSnapshot* curr_snapshot = nullptr;
    Span<const ChrysmCrystalProp> chrysm_props{};
    Span<const DragonGeneProp> dragon_gene_props{};
    f64 alpha = 1.0;
    f64 anim_time_sec = 0.0;
    u32 viewport_width = 1280u;
    u32 viewport_height = 720u;
    f32 time_of_day = 0.35f;
    bool interior = false;
};

struct ProjectedAreaMesh {
    u64 draw_id = 0u;
    usize vertex_offset = 0u;
    usize vertex_count = 0u;
    usize index_offset = 0u;
    usize index_count = 0u;
    sdk::Float3 aabb_min{0.0f, 0.0f, 0.0f};
    sdk::Float3 aabb_max{0.0f, 0.0f, 0.0f};
    SurfaceMaterialSpec material{};
    bool is_occluder = false;
    bool casts_shadow = false;
};

struct ProjectedBillboardActor {
    u64 entity_id = 0u;
    VisualActorRole role = VisualActorRole::FieldNpc;
    sdk::Float3 position{0.0f, 0.0f, 0.0f};
    f32 ground_y = 0.0f;
    f32 half_width = 0.45f;
    f32 half_height = 0.90f;
    sdk::Float3 billboard_normal{0.0f, 0.25f, 0.968246f};
    sdk::Float2 uv_min{0.0f, 0.0f};
    sdk::Float2 uv_max{1.0f, 1.0f};
    u64 texture_id = 0u;
    u64 sprite_key_hash = 0u;
    usize first_sprite_index = 0u;
    usize sprite_count = 0u;
    usize composition_layer_count = 0u;
    bool parent_suppressed = false;
    bool inherit_shadow = true;
    bool grounded = true;
    f32 alpha_cutout_threshold = 0.5f;
};

struct ProjectedSceneFrame {
    u64 tick = 0u;
    u64 cut_epoch = 0u;
    u32 area_id = 0u;
    u32 viewport_width = 320u;
    u32 viewport_height = 240u;
    u32 target_refresh_hz = 60u;
    f64 interpolation_alpha = 1.0;
    bool subtick_interpolated = false;
    bool widescreen_active = false;
    bool vanilla_bypass = false;

    sdk::CameraView camera{};
    sdk::SceneEnvironment environment{};

    std::vector<sdk::MeshVertex> vertices{};
    std::vector<PbrVertexTangent> tangents{};
    std::vector<u32> indices{};
    std::vector<sdk::MeshDraw> meshes{};
    std::vector<ProjectedAreaMesh> area_meshes{};
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<sdk::DrawMeta> draw_metas{};
    std::vector<sdk::LocalLight> local_lights{};
    std::vector<sdk::VfxCue> vfx_cues{};
    std::vector<ProjectedBillboardActor> billboard_actors{};
};

class SceneProjector {
public:
    SceneProjector() = default;

    [[nodiscard]] static SceneActorStateSnapshot CaptureActors(const sim_field::FieldEngine& field,
                                                               const sim_battle::BattleState* battle,
                                                               const sim_minigames::FishingState* fishing,
                                                               sim_world::GamePhase phase, u64 tick, u64 cut_epoch);

    [[nodiscard]] static sdk::Float3 SrgbToLinear(sdk::ColorRGBA srgb) noexcept;

    // Passive non-emissive crystal material for raw/broken Chrysm preserving vivid amethyst-violet hue.
    [[nodiscard]] static SurfaceMaterialSpec BuildChrysmMaterial(bool broken_shard,
                                                                 const EnhancementPolicy& policy) noexcept;

    // Subtle reactive hue-locked glow strictly for Dragon Genes (never washes out to white).
    [[nodiscard]] static SurfaceMaterialSpec BuildDragonGeneMaterial(u8 gene_id, f32 reactivity,
                                                                     const EnhancementPolicy& policy) noexcept;

    // Camera-facing billboard normal with subtle upright hemisphere bias for readable sprite shading.
    [[nodiscard]] static sdk::Float3 ComputeBillboardLightingNormal(const sdk::Float3& camera_to_actor,
                                                                    f32 vertical_bias = 0.25f) noexcept;

    // Orthonormal MikkTSpace-style tangent + handedness bitangent sign from triangle positions and UVs.
    static void ComputeOrthonormalTbn(const sdk::Float3& p0, const sdk::Float3& p1, const sdk::Float3& p2,
                                      const sdk::Float2& uv0, const sdk::Float2& uv1, const sdk::Float2& uv2,
                                      const sdk::Float3& normal, PbrVertexTangent& out_tbn) noexcept;

    [[nodiscard]] ProjectedSceneFrame Project(const SceneProjectionInput& input, const EnhancementPolicy& policy) const;

    [[nodiscard]] bool SubmitToRender(const sdk::HostServiceTable& services,
                                      const ProjectedSceneFrame& frame) const noexcept;
};

} // namespace bof3::view
