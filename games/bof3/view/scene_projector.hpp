#pragma once

// Pure read-only Plane 4 Scene Projector.
// Projects const Plane 2 simulation snapshots + PrototypeCatalog + retail EMI/TMD/TIM
// assets + EnhancementPolicy into generic sdk::abi PODs and sim::RenderFrameOutput
// (CameraView, SceneEnvironment, MeshDraw, SpriteDraw, DrawMeta, LocalLight, VfxCue,
// CLUT/palette atlases, TIM texture descriptors, and orthonormal MikkTSpace TBN tangents).
// Zero sim mutation; zero GPU driver, Vulkan, OpenGL, SDL, or bof3-decomp calls.

#include <bof3/assets/import/area_sprites.hpp>
#include <bof3/assets/import/field_routes.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/view/scene_presentation.hpp>
#include <bof3/view/view_policy.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/modding/sprite_extensions.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace sim {
struct RenderFrameOutput;
} // namespace sim

namespace bof3 {
struct FieldMap;
namespace sim_world {
struct WorldNavState;
}
namespace sim_battle {
struct BattleState;
}
namespace sim_minigames {
struct FairyVillageState;
struct FishingState;
} // namespace sim_minigames
namespace assets::import::field_bake {
struct FieldSources;
}
} // namespace bof3

namespace bof3::view {

// Field projection uses a 128-unit tile and a 240-line virtual display.
inline constexpr f32 kFieldUnitsPerCell = 128.0f;
inline constexpr f32 kFieldHeightScale = 0.5f / kFieldUnitsPerCell;
// One field corner step represents 16 projection units per 128-unit cell, twice the catalog height.
inline constexpr f32 kProjectionHeightScale = 2.0f;
inline constexpr f32 kFieldFocalPixels = 1000.0f;
inline constexpr f32 kFieldRestDistance = sim_field::kCameraBaseDepthZ / kFieldUnitsPerCell;
inline constexpr f32 kSpriteTexelSize = kFieldRestDistance / kFieldFocalPixels;

enum class AssetDescriptorSource : u8 {
    CatalogMetadata = 0u,
    RetailEmiArchive = 1u,
    RetailTimBinary = 2u,
    RetailTmdBinary = 3u,
    MaterialPack = 4u,
};

[[nodiscard]] ActorVisualSnapshot CaptureFieldActor(const sim_field::FieldActorRecord& act, u32 area_id,
                                                    i16 ground_height);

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
    u64 revision = 1u;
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
    std::shared_ptr<const std::vector<::core::byte>> shared_pixels{};

    [[nodiscard]] ::core::ByteSpan Pixels() const noexcept {
        return shared_pixels ? ::core::ByteSpan{*shared_pixels} : ::core::ByteSpan{pixels};
    }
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

struct PreviewCamera {
    Opt<sdk::Float3> focus{};
    bool reframe = false;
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
    Opt<u32> party_walk_ticks{};
    u32 viewport_width = 1280u;
    u32 viewport_height = 720u;
    f32 time_of_day = 0.35f;
    bool interior = false;
    const sim_party::PartySimulationState* party = nullptr;
    const sim_world::WorldNavState* world_nav = nullptr;
    const sim_minigames::FairyVillageState* fairy_village = nullptr;
    Opt<sim_world::GamePhase> overlay_phase{};
    PreviewCamera preview_camera{};

    [[nodiscard]] constexpr sdk::PresentationPhase PresentationPhase() const noexcept {
        using sim_world::GamePhase;
        switch (overlay_phase.value_or(phase)) {
        case GamePhase::Title:
            return sdk::PresentationPhase::Menu;
        case GamePhase::Field:
        case GamePhase::FairyVillage:
            return sdk::PresentationPhase::Field;
        case GamePhase::Dialogue:
            return sdk::PresentationPhase::Substate;
        case GamePhase::Camp:
            return sdk::PresentationPhase::Camp;
        case GamePhase::Shop:
            return sdk::PresentationPhase::Shop;
        case GamePhase::Battle:
            return sdk::PresentationPhase::Battle;
        case GamePhase::WorldMap:
            return sdk::PresentationPhase::Overworld;
        case GamePhase::Fishing:
            return sdk::PresentationPhase::Fishing;
        case GamePhase::Cutscene:
        case GamePhase::Ending:
            return sdk::PresentationPhase::Cutscene;
        }
        return sdk::PresentationPhase::Substate;
    }
};

inline constexpr u32 kActorLayer = 11u;
inline constexpr u32 kQuadSize = 4u;
enum class QuadShading : u8 { Flat, Terrain };

struct ProjectedMeshBuffers {
    // MeshDraw points into these vectors. Moving preserves their addresses, copying would not.
    ProjectedMeshBuffers() = default;
    ProjectedMeshBuffers(ProjectedMeshBuffers&&) noexcept = default;
    ProjectedMeshBuffers& operator=(ProjectedMeshBuffers&&) noexcept = default;

    std::vector<sdk::MeshVertex> vertices{};
    std::vector<PbrVertexTangent> tangents{};
    std::vector<u32> indices{}; // Each draw indexes from its own vertex_offset.
    struct ModelFace {
        u32 owner, quad;
    };
    std::vector<ModelFace> model_faces{}; // Source identity survives atlas and foliage batching.

    void AppendQuadWithTbn(usize vertex_offset, const std::array<sdk::Float3, kQuadSize>& pos,
                           const std::array<sdk::Float2, kQuadSize>& uvs, sdk::ColorRGBA color,
                           QuadShading shading = QuadShading::Flat);
};

[[nodiscard]] f32 PropLightRadius(f32 half_width) noexcept;
[[nodiscard]] f32 ChrysmPulse(f64 time) noexcept;
[[nodiscard]] SurfaceMaterialSpec BuildTileMaterial(u8 cell_code, const EnhancementPolicy& policy) noexcept;

[[nodiscard]] constexpr u64 GroundDrawId(u32 area) noexcept {
    constexpr u64 kTerrainBase = 0x1000u;
    constexpr u64 kDrawsPerArea = 16u;
    return kTerrainBase + static_cast<u64>(area) * kDrawsPerArea;
}

struct ProjectedAreaMesh {
    u64 draw_id = 0u;
    usize vertex_offset = 0u;
    usize vertex_count = 0u;
    usize index_offset = 0u;
    usize index_count = 0u;
    sdk::Float3 aabb_min{0.0f, 0.0f, 0.0f};
    sdk::Float3 aabb_max{0.0f, 0.0f, 0.0f};
    SurfaceMaterialSpec material{};
    u8 blend = sdk::kBlendAlpha;
    u8 sort_bias = 0u;
    u8 panel_range = 0u;
    u8 panel_flags = 0u;
    sdk::Float3 panel_anchor{};
    u32 panel_index{};
    bool semi_transparent = false;
    bool is_occluder = false;
    bool casts_shadow = false;
    u64 clut_palette_id = 0u;
    u16 clut_row = 0u;
    AssetDescriptorSource asset_source = AssetDescriptorSource::CatalogMetadata;
    Str source_emi_path{};
    // Static draws keep their buffers alive even when a new area replaces the attachment.
    std::shared_ptr<const ProjectedMeshBuffers> fixed_geometry{};

    [[nodiscard]] const ProjectedMeshBuffers& Geometry(const ProjectedMeshBuffers& frame) const noexcept {
        return fixed_geometry ? *fixed_geometry : frame;
    }
    void ExpandBounds(const std::array<sdk::Float3, kQuadSize>& quad) noexcept;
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
    Opt<u32> panel_index{};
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

struct BattleArena {
    u16 encounter;
    u16 enemy;
    sdk::Float3 origin;
    f32 party_y;
    f32 enemy_y;
    sdk::Float3 camera_target;
    Opt<sdk::Float3> enemy_spawn{};
    bool party_on_right = false;
    sdk::Float2 wing_extent{};

    [[nodiscard]] sdk::Float3 Place(sdk::Float3 position, u32 slot) const noexcept {
        if (enemy_spawn) return slot == 0u ? origin : *enemy_spawn;
        return {position.x + origin.x, position.y + (slot == 0u ? party_y : enemy_y), position.z + origin.z};
    }
};

struct ProjectedSceneFrame : ProjectedMeshBuffers {
    void ClearForReuse() noexcept;
    void AppendPropLight(const SurfaceMaterialSpec& mat, sdk::Float3 center, f32 half_width);

    [[nodiscard]] ProjectedAreaMesh& EmplaceAreaMesh();
    [[nodiscard]] ProjectedBillboardActor& EmplaceBillboardActor();
    [[nodiscard]] ProjectedTextureAtlas& EmplaceTexture();
    [[nodiscard]] ProjectedClutAtlas& EmplaceClut();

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
    Opt<BattleArena> arena{};
    sdk::SceneEnvironment environment{};
    ProjectedEmiAssetSummary emi_summary{};

    std::vector<sdk::MeshDraw> meshes{};
    std::vector<ProjectedAreaMesh> area_meshes{};
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<sdk::DrawMeta> draw_metas{};
    std::vector<sdk::LocalLight> local_lights{};
    std::vector<sdk::VfxCue> vfx_cues{};
    std::vector<ProjectedBillboardActor> billboard_actors{};
    std::vector<ProjectedTextureAtlas> textures{};
    std::vector<ProjectedClutAtlas> clut_palettes{};

private:
    std::vector<ProjectedAreaMesh> m_recycled_area_meshes{};
    std::vector<ProjectedBillboardActor> m_recycled_billboards{};
    std::vector<ProjectedTextureAtlas> m_recycled_textures{};
    std::vector<ProjectedClutAtlas> m_recycled_cluts{};
};

void OrderFieldDraws(ProjectedSceneFrame& frame);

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

[[nodiscard]] constexpr sdk::Float3 BattleLane(bool player, u32 slot) noexcept {
    constexpr u32 kLanes = 4u;
    constexpr f32 kLaneSpacing = 1.8f;
    constexpr f32 kFirstLane = -2.7f;
    constexpr f32 kSideOffset = 2.4f;
    const f32 lane = static_cast<f32>(slot % kLanes) * kLaneSpacing + kFirstLane;
    return {player ? -kSideOffset : kSideOffset, 0.0f, lane};
}

struct CachedFieldTerrain;

struct FieldModelShape {
    using Quad = std::array<u32, kQuadSize>;
    std::vector<Vec3> positions;
    std::vector<Quad> quads;
    bool lit{};
};

// Preview transforms live in the same coordinate system as the emitted mesh.
struct FieldModelPose {
    u32 id{};
    u32 model{};
    sdk::Float3 position{};
    f32 yaw{};
    f32 scale = 1.0f;
    usize script_bytes{};
    usize conditions{};
    sdk::ColorRGBA tint{};
    StrView name{};
    std::shared_ptr<const FieldModelShape> shape{};
    ankerl::unordered_dense::map<u32, Vec3> edits{};
    [[nodiscard]] Vec3 Local(u32 index) const;
};

struct FieldTransform {
    explicit FieldTransform(const FieldModelPose& pose);
    [[nodiscard]] sdk::Float3 World(Vec3 point) const;
    [[nodiscard]] Vec3 Local(Vec3 point) const;

private:
    sdk::Float3 origin;
    f32 scale, cosine, sine;
};

inline constexpr f32 kFieldCornerStep = 16.0f / kFieldUnitsPerCell;
struct FieldPreviewEdits {
    struct Height {
        u32 x, z;
        std::array<::core::i8, 4> corners;
        std::array<::core::i8, 4> original;
    };
    std::vector<Height> heights;
    std::vector<FieldModelPose> models;
    [[nodiscard]] bool Empty() const { return heights.empty() && models.empty(); }
};

struct CachedEmiAreaAsset {
    struct SetupActor {
        sim_field::FieldActorRecord actor;
        FieldGuard guard;
        Opt<assets::import::FieldRoutePoint> offset;
        std::vector<u8> route{};
    };
    static constexpr u8 kPartyPanel = 11u;
    static constexpr u8 kAttachMode = 7u;
    using SetupSnapshot = ::core::SmallVector<ActorVisualSnapshot, sim_field::kRetailActorLimit>;

    u32 area_id = 0u;
    Str emi_path{};
    u32 map_width = 0u;
    u32 map_height = 0u;
    u32 tile_count = 0u;
    u32 cell_count = 0u;
    std::shared_ptr<const CachedFieldTerrain> terrain{};
    assets::import::FieldTravel travel{};
    [[nodiscard]] Span<const MusicZone> Zones() const;
    std::vector<FieldModelPose> placements{};
    std::vector<Opt<ProjectedAreaMesh>> model_overrides{};
    Opt<assets::import::ScrollRamp> scroll{};
    std::vector<sim_field::FieldTile> tiles{};
    std::vector<ProjectedClutAtlas> cluts{};
    std::vector<ProjectedTextureAtlas> textures{};
    std::shared_ptr<const assets::import::AreaSprites> actors{};
    std::vector<CachedTmdMesh> tmd_meshes{};
    std::vector<SetupActor> setup{};
    std::vector<BattleArena> arenas{};
    assets::import::EnemySpritesBySlot enemies{};

    // As with FieldClip, the pixels can be retained but the clip is borrowed until the next lookup.
    struct EnemyPose {
        u16 slot;
        bool complete_wings;
    };
    [[nodiscard]] const assets::import::FieldSpriteClip* EnemyClip(u32 enemy_id, EnemyPose pose) const;

    [[nodiscard]] Opt<BattleArena> FindArena(const SceneProjectionInput& input) const noexcept;
    [[nodiscard]] std::vector<sim_field::FieldActorRecord> EntryRoutes(const SceneProjectionInput& input) const;
    void CaptureSetupActors(const SceneProjectionInput& input, SetupSnapshot& out) const;
    void BakeTerrain(FieldMap&& map, const assets::import::field_bake::FieldSources& sources,
                     const FieldPreviewEdits& edits = {});
    void EmitTerrain(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                     ProjectedSceneFrame& out) const;
};

// Full (untagged) mesh owner in one area. The optional light uses world units relative
// to the mesh bounds center. Only individual TMD objects can own an authored light.
struct FieldMeshMaterial {
    u32 area_id = 0u;
    u64 draw_id = 0u;
    u64 normal_tex_id = 0u;
    u64 orm_tex_id = 0u;
    u64 emissive_tex_id = 0u;
    Opt<sdk::LocalLight> light{};
    u64 albedo_tex_id = 0u;
    u64 height_tex_id = 0u;
    u64 palette_tex_id = 0u;
    std::shared_ptr<const ProjectedAreaMesh> model{};
};

struct AttachedAssetCache {
    [[nodiscard]] static u64 Key(u64 domain, StrView source, u64 index) noexcept;

    struct BattleView {
        const SceneProjectionInput& input;
        const BattleArena* arena;
    };
    [[nodiscard]] const assets::import::FieldSpriteClip* BattlePose(const ActorVisualSnapshot& actor,
                                                                    BattleView view) const;

    assets::import::FieldPartySprites party{};
    std::vector<CachedEmiAreaAsset> areas{};
    [[nodiscard]] auto FindArea(this auto& self, u32 id) noexcept -> decltype(self.areas.data()) {
        for (auto& area : self.areas)
            if (area.area_id == id) return &area;
        return nullptr;
    }

    std::vector<ProjectedTextureAtlas> tims{};
    std::vector<ProjectedClutAtlas> tim_cluts{};
    std::vector<CachedTmdMesh> tmds{};
    using FieldBindings = ankerl::unordered_dense::map<u64, FieldMeshMaterial>;
    ankerl::unordered_dense::map<u32, FieldBindings> field_materials{};
    ankerl::unordered_dense::map<u64, ProjectedTextureAtlas> field_maps{};
    visuals::Presentation presentation{};
    ankerl::unordered_dense::map<u32, ProjectedTextureAtlas> sprites{};
};

struct FieldAreaSource {
    StrView emi_path;
    ::core::ByteSpan emi_bytes;
    ::core::ByteSpan executable;
};

class SceneProjector {
public:
    SceneProjector() = default;

    // Each PL group stores three sections in the order of its hexadecimal character IDs.
    static constexpr std::array<StrView, 5> kPartyArchives{
        "BIN/PLCHAR/PL012.EMI", "BIN/PLCHAR/PL349.EMI", "BIN/PLCHAR/PL567.EMI",
        "BIN/PLCHAR/PL278.EMI", "BIN/PLCHAR/PL27A.EMI",
    };
    [[nodiscard]] bool AttachPartyEmiBytes(StrView emi_path, Span<const ::core::byte> emi_bytes) {
        return m_attached.party.Attach(emi_path, emi_bytes);
    }
    [[nodiscard]] bool HasPartySprite(u32 id) const { return m_attached.party.Find(id, 0u) != nullptr; }
    [[nodiscard]] bool LoadBattleReady(u32 id, auto& disc) {
        if (m_attached.party.BattleReady(id)) return true;
        const auto path = assets::import::FieldPartySprites::BattleArchive(id);
        if (path.empty()) return false;
        const auto bytes = disc.ReadFile(path);
        return bytes && m_attached.party.AttachBattleReady(id, std::as_bytes(std::span{*bytes}));
    }

    [[nodiscard]] const CachedEmiAreaAsset* AttachedArea(u32 area_id) const noexcept;
    [[nodiscard]] bool UpdateFieldModel(u32 area_id, const FieldModelPose& pose);
    [[nodiscard]] Opt<assets::import::ScrollRamp> EntryScroll(u32 area_id) const noexcept;
    [[nodiscard]] Opt<sim_field::FieldActorRecord> OpeningActor(::core::ByteSpan route, u32 character,
                                                                sim_field::Facing facing) const;

    // Optional raw retail EMI / TIM / TMD asset attachment (read-only cache; zero sim mutation).
    [[nodiscard]] bool AttachAreaEmiBytes(u32 area_id, StrView emi_path, ::core::ByteSpan emi_bytes);
    [[nodiscard]] bool AttachFieldArea(u32 area_id, FieldAreaSource source, const FieldPreviewEdits& edits = {});
    [[nodiscard]] bool AttachTimBytes(u64 texture_id, u64 palette_id, u32 area_id, StrView source_path,
                                      Span<const ::core::byte> tim_bytes);
    [[nodiscard]] bool AttachTmdBytes(u32 area_id, StrView source_path, Span<const ::core::byte> tmd_bytes);
    [[nodiscard]] bool AttachFieldMaterial(const FieldMeshMaterial& material);
    [[nodiscard]] ::core::Expected<void, Str> AttachFieldPacks(const sdk::HostServiceTable* services,
                                                               Span<const Str> entries);
    void ReplaceFieldMaterials(SceneProjector&& staged) noexcept {
        m_attached.field_materials.swap(staged.m_attached.field_materials);
        m_attached.field_maps.swap(staged.m_attached.field_maps);
        m_attached.presentation = std::move(staged.m_attached.presentation);
        m_attached.sprites.swap(staged.m_attached.sprites);
    }
    // Replace the staged field without decoding the party or dropping authored material bindings.
    void ReplaceAreas(SceneProjector&& staged) noexcept { m_attached.areas = std::move(staged.m_attached.areas); }
    void ClearAttachedAssets() noexcept { m_attached = {}; }
    [[nodiscard]] bool HasVisibleFieldTile(u32 area_id, u32 x, u32 y) const noexcept;
    [[nodiscard]] sim_field::Offset2I32 FindClearPreviewCell(const sim_field::FieldMapGrid& map,
                                                             sim_field::ScriptRuntimeContext context,
                                                             sim_field::Offset2I32 origin) const;
    [[nodiscard]] bool HasAttachedAreaEmi(u32 area_id) const noexcept;

    static void RefreshActors(const ActorCaptureContext& ctx, SceneActorStateSnapshot& snapshot);
    [[nodiscard]] static SceneActorStateSnapshot CaptureActors(const ActorCaptureContext& ctx);
    [[nodiscard]] static SceneActorStateSnapshot CaptureActors(const sim_field::FieldEngine& field,
                                                               const sim_battle::BattleState* battle,
                                                               const sim_minigames::FishingState* fishing,
                                                               sim_world::GamePhase phase, u64 tick, u64 cut_epoch);

    [[nodiscard]] static sdk::Float3 SrgbToLinear(sdk::ColorRGBA srgb) noexcept;

    // Authored raw and broken Chrysm use subtle hue-locked violet emission with PBR enabled.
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

    void ProjectInto(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                     ProjectedSceneFrame& out) const;
    [[nodiscard]] ProjectedSceneFrame Project(const SceneProjectionInput& input, const EnhancementPolicy& policy) const;

    static void PopulateRenderFrameOutput(const ProjectedSceneFrame& frame, ::sim::RenderFrameOutput& out);
    static void PopulateRenderFrameOutput(ProjectedSceneFrame&& frame, ::sim::RenderFrameOutput& out);
    [[nodiscard]] ::sim::RenderFrameOutput ProjectToRenderFrameOutput(const SceneProjectionInput& input,
                                                                      const EnhancementPolicy& policy) const;

    [[nodiscard]] static bool SubmitToRender(const sdk::HostServiceTable& services,
                                             const ProjectedSceneFrame& frame) noexcept;

private:
    void ApplyFieldMaterials(const EnhancementPolicy& policy, ProjectedSceneFrame& out) const;
    void EmitBattleImpacts(const SceneProjectionInput& input, sdk::Float3 camera, ProjectedSceneFrame& out) const;

    AttachedAssetCache m_attached{};
    mutable modding::SpriteCompositionPlan m_composition_plan{};
    mutable std::vector<sim_field::FieldTile> m_tile_scratch{};
    mutable SceneActorStateSnapshot m_actor_snapshot_scratch{};
};

} // namespace bof3::view
