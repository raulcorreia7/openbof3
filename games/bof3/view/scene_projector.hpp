#pragma once

// Pure read-only Plane 4 Scene Projector.
// Projects const Plane 2 simulation snapshots + PrototypeCatalog + retail EMI/TMD/TIM
// assets + EnhancementPolicy into generic sdk::abi PODs and sim::RenderFrameOutput
// (CameraView, SceneEnvironment, MeshDraw, SpriteDraw, DrawMeta, LocalLight, VfxCue,
// CLUT/palette atlases, TIM texture descriptors, and orthonormal MikkTSpace TBN tangents).
// Zero sim mutation; zero GPU driver, Vulkan, OpenGL, SDL, or bof3-decomp calls.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <bof3/view/view_policy.hpp>
#include <engine/modding/sprite_extensions.hpp>

#include <vector>

namespace sim {
struct RenderFrameOutput;
} // namespace sim

namespace bof3::view {

enum class AssetDescriptorSource : u8 {
    CatalogMetadata = 0u,
    RetailEmiArchive = 1u,
    RetailTimBinary = 2u,
    RetailTmdBinary = 3u,
};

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

struct ProjectedClutAtlas {
    u64 palette_id = 0u;
    u32 area_id = 0u;
    u16 row_count = 1u;
    u16 colors_per_row = 16u;
    AssetDescriptorSource source = AssetDescriptorSource::CatalogMetadata;
    Str source_emi_path{};
    std::vector<u32> rgba8888{};
};

struct ProjectedTextureAtlas {
    u64 texture_id = 0u;
    u64 clut_palette_id = 0u;
    u32 area_id = 0u;
    u32 width = 0u;
    u32 height = 0u;
    u8 format = sdk::kTextureFormatRGBA8;
    u8 tim_bpp = 4u;
    bool nearest = true;
    AssetDescriptorSource source = AssetDescriptorSource::CatalogMetadata;
    Str source_emi_path{};
    std::vector<::core::byte> pixels{};
};

struct ProjectedEmiAssetSummary {
    u32 area_id = 0u;
    Str emi_path{};
    u32 map_width = 0u;
    u32 map_height = 0u;
    u32 tile_count = 0u;
    u32 cell_count = 0u;
    u32 tmd_object_count = 0u;
    u32 tim_texture_count = 0u;
    u32 clut_bank_count = 0u;
    bool backed_by_raw_emi = false;
};

struct ActorCaptureContext {
    const sim_field::FieldEngine* field = nullptr;
    const sim_battle::BattleState* battle = nullptr;
    const sim_minigames::FishingState* fishing = nullptr;
    const sim_party::PartySimulationState* party = nullptr;
    const sim_world::WorldNavState* world_nav = nullptr;
    const sim_minigames::FairyVillageState* fairy_village = nullptr;
    const data::PrototypeCatalog* catalog = nullptr;
    sim_world::GamePhase phase = sim_world::GamePhase::Field;
    u64 tick = 0u;
    u64 cut_epoch = 0u;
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
    const sim_party::PartySimulationState* party = nullptr;
    const sim_world::WorldNavState* world_nav = nullptr;
    const sim_minigames::FairyVillageState* fairy_village = nullptr;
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
    u64 clut_palette_id = 0u;
    u16 clut_row = 0u;
    AssetDescriptorSource asset_source = AssetDescriptorSource::CatalogMetadata;
    Str source_emi_path{};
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
    u64 palette_id = 0u;
    u16 palette_row = 0u;
    Str sprite_source_id{};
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
    ProjectedEmiAssetSummary emi_summary{};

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
    std::vector<ProjectedTextureAtlas> textures{};
    std::vector<ProjectedClutAtlas> clut_palettes{};
};

struct CachedTmdMesh {
    u32 area_id = 0u;
    u64 mesh_id = 0u;
    Str source_path{};
    std::vector<sdk::MeshVertex> vertices{};
    std::vector<PbrVertexTangent> tangents{};
    std::vector<u32> indices{};
    sdk::Float3 aabb_min{0.0f, 0.0f, 0.0f};
    sdk::Float3 aabb_max{0.0f, 0.0f, 0.0f};
};

struct CachedEmiAreaAsset {
    u32 area_id = 0u;
    Str emi_path{};
    u32 map_width = 0u;
    u32 map_height = 0u;
    u32 tile_count = 0u;
    u32 cell_count = 0u;
    std::vector<sim_field::FieldTile> tiles{};
    std::vector<ProjectedClutAtlas> cluts{};
    std::vector<ProjectedTextureAtlas> textures{};
    std::vector<CachedTmdMesh> tmd_meshes{};
};

struct AttachedAssetCache {
    std::vector<CachedEmiAreaAsset> areas{};
    std::vector<ProjectedTextureAtlas> tims{};
    std::vector<ProjectedClutAtlas> tim_cluts{};
    std::vector<CachedTmdMesh> tmds{};
};

class SceneProjector {
public:
    SceneProjector() = default;

    // Optional raw retail EMI / TIM / TMD asset attachment (read-only cache; zero sim mutation).
    [[nodiscard]] bool AttachAreaEmiBytes(u32 area_id, StrView emi_path, Span<const ::core::byte> emi_bytes);
    [[nodiscard]] bool AttachTimBytes(u64 texture_id, u64 palette_id, u32 area_id, StrView source_path,
                                      Span<const ::core::byte> tim_bytes);
    [[nodiscard]] bool AttachTmdBytes(u32 area_id, StrView source_path, Span<const ::core::byte> tmd_bytes);
    void ClearAttachedAssets() noexcept { m_attached = {}; }
    [[nodiscard]] bool HasAttachedAreaEmi(u32 area_id) const noexcept;

    [[nodiscard]] static SceneActorStateSnapshot CaptureActors(const ActorCaptureContext& ctx);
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

    void PopulateRenderFrameOutput(const ProjectedSceneFrame& frame, ::sim::RenderFrameOutput& out) const;
    [[nodiscard]] ::sim::RenderFrameOutput ProjectToRenderFrameOutput(const SceneProjectionInput& input,
                                                                      const EnhancementPolicy& policy) const;

    [[nodiscard]] bool SubmitToRender(const sdk::HostServiceTable& services,
                                      const ProjectedSceneFrame& frame) const noexcept;

private:
    AttachedAssetCache m_attached{};
};

} // namespace bof3::view
