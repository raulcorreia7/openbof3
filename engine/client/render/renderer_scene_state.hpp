#pragma once

#include <engine/modding/sprite_extensions.hpp>

#include "renderer_types.hpp"

namespace client::internal {

struct Batch {
    i32 layer = 0;
    TextureHandle image{};
    TextureHandle brightmap{};
    usize start = 0u;
    usize count = 0u;
    bool use_static_vb = false;
    bool indexed_quads = false;
    sim::BlendMode blend = sim::BlendMode::Alpha;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    bool present_image = false;
    u32 order = 0u;
    Vec4 viewport_rect{};
    usize retained_draw_idx = kInvalidRetainedDraw;
    usize source_world_mesh = kInvalidWorldMesh;
    i32 suborder = 0;
    bool use_nearest_sampler = false;
    bool use_repeat_sampler = false;
    bool has_scissor = false;
    ScissorRect scissor{};
    bool reorderable_opaque = false;
};

[[nodiscard]] constexpr bool IsReorderableOpaqueBatch(sim::BlendMode blend, bool depth_test, bool depth_write,
                                                      bool solid_flash, bool present_image) noexcept {
    return depth_test && depth_write && blend == sim::BlendMode::Alpha && !solid_flash && !present_image;
}

[[nodiscard]] constexpr bool CanMergeAdjacentBatches(const Batch& a, const Batch& b) noexcept {
    if (a.use_static_vb || b.use_static_vb || a.present_image || b.present_image) return false;
    if (a.retained_draw_idx != kInvalidRetainedDraw || b.retained_draw_idx != kInvalidRetainedDraw) return false;
    if (a.source_world_mesh != b.source_world_mesh) return false;
    if (a.indexed_quads != b.indexed_quads || a.start + a.count != b.start) return false;
    if (a.layer != b.layer || a.suborder != b.suborder) return false;
    if (a.image != b.image || a.brightmap != b.brightmap) return false;
    if (a.use_nearest_sampler != b.use_nearest_sampler || a.use_repeat_sampler != b.use_repeat_sampler) return false;
    if (a.blend != b.blend || a.depth_test != b.depth_test || a.depth_write != b.depth_write ||
        a.solid_flash != b.solid_flash) {
        return false;
    }
    if (a.has_scissor != b.has_scissor) return false;
    if (a.has_scissor && (a.scissor.x != b.scissor.x || a.scissor.y != b.scissor.y ||
                          a.scissor.width != b.scissor.width || a.scissor.height != b.scissor.height)) {
        return false;
    }
    return true;
}

struct ProjectedSpriteMeta {
    Vec3 world_pos{};
    u64 texture_id = 0u;
    u64 parent_entity_id = 0u;
    usize source_index = 0u;
    f32 tint_alpha = 1.0f;
    bool world_space = false;
    bool is_composed_child = false;
    bool parent_suppressed = false;
    bool inherit_shadow = true;
    // Borrowed from the registry between projection and batch submission in the same frame.
    const modding::SpriteExtensionTile* extension = nullptr;
};

struct SpriteShadow {
    u64 owner = 0u;
    f32 row = 0.0f;
    bool grounded = false;
    bool world_space = false;
    Vec2 support_x_depth{};
    bool operator==(const SpriteShadow&) const = default;
};

// Only row indices survive between frames. The source metadata belongs to the current submission.
class SpriteDrawIndex {
public:
    void Rebuild(Span<const contract::DrawMeta> rows, usize source_count);
    [[nodiscard]] const contract::DrawMeta* Resolve(const ProjectedSpriteMeta& sprite,
                                                    Span<const contract::DrawMeta> rows) const noexcept;

private:
    struct Candidates {
        static constexpr usize kMissing = std::numeric_limits<usize>::max();
        usize actor = kMissing;
        usize exact = kMissing;
        usize source = kMissing;
    };
    [[nodiscard]] const Candidates& Lookup(u64 id) const noexcept;
    [[nodiscard]] usize MatchTexture(u64 texture_id) const noexcept;

    ankerl::unordered_dense::map<u64, Candidates> m_by_id;
    std::vector<usize> m_positional;
};

struct Scene {
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;
    std::vector<Vertex> quad_vertices;
    std::vector<Vertex> static_vertices;
    std::vector<Batch> static_batches;
    std::vector<RetainedDrawItem> retained_draws;
    std::vector<ProjectedSprite> projected_sprites;
    std::vector<ProjectedSpriteMeta> projected_sprite_meta;
    std::vector<modding::SpriteJointBox> sprite_joints;
    modding::SpriteCompositionPlan sprite_composition;
    SpriteDrawIndex sprite_draws;
    SceneLocalLightBlock local_lights{};
    TextureHandle particle_atlas_tex{};
    bool vanilla_mode = false;
    bool project_sprite_shadows = false;
    std::vector<SpriteShadow> sprite_shadows;
    ankerl::unordered_dense::set<u64> explicit_shadow_ids;
    ankerl::unordered_dense::set<u64> world_shadow_owners;
    ShadowTemporalSmoother shadow_smoother{};
    WidescreenWingRevealTracker wing_reveal{};
    u64 last_camera_cut_epoch = 0u;
    f32 last_anim_time_sec = 0.0f;
    u64 cached_static_hash = 0u;
    u64 cached_static_handle_hash = 0u;
    u64 static_geometry_generation = 0u;
    u64 cached_static_generation = 0u;
    u64 static_hash_skips = 0u;
    usize cached_static_count = 0u;
    u32 next_batch_order = 0u;
    bool static_vb_dirty = true;
    bool static_geometry_dirty = true;
    bool flash_reduction = false;
    bool attenuate_ui_flashes = false;

    struct Caption {
        Str text;
        ShapedRun run;
    };
    std::vector<Caption> captions;

    [[nodiscard]] bool Empty() const noexcept {
        return vertices.empty() && static_vertices.empty() && quad_vertices.empty() && retained_draws.empty();
    }
    void MarkStaticGeometryDirty() noexcept {
        static_geometry_dirty = true;
        ++static_geometry_generation;
    }
    void Begin(const SceneBeginDesc& desc, usize emitted = 0u);
    void BeginQuads(i32 layer, TextureHandle image = {}, sim::BlendMode blend = sim::BlendMode::Alpha,
                    bool has_scissor = false, ScissorRect scissor = {}, Opt<bool> use_nearest = std::nullopt,
                    bool use_repeat = false);
    void Rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel = {0.5f, 0.5f}, Vec2 extent = {}, f32 depth = 0.0f);
    bool Label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached);
    bool Geometry(const sim::RenderFrameOutput& frame, Span<Texture> images);
    void AppendFxGeometry(const VisualFxSystem& fx, WeatherParticlePool& pool, UVec2 viewport,
                          const WorldLightingState* lighting = nullptr, f32 dt_sec = 0.0f);
};

struct PaletteBinding {
    u64 id = 0u;
    core::u16 row = 0u;
    constexpr bool operator==(const PaletteBinding&) const noexcept = default;

    [[nodiscard]] constexpr PaletteBinding ForDraw(const sim::RetainedMeshDrawCmd& draw) const noexcept {
        return draw.palette_id == 0u ? *this : PaletteBinding{draw.palette_id, draw.palette_row};
    }
};

struct IndexedTextureRow {
    PaletteBinding binding{};
    Texture texture{};
    std::vector<u32> colors;
    bool used = false;
};

struct WorldTextureSlot {
    Texture texture;
    u64 revision = 0u;
    bool nearest = true;
    bool seen = false;
    bool source_rg = false;
    usize upload_index = 0u;
    std::vector<IndexedTextureRow> rows;

    void Release(Device& device);
};

using WorldTextureMap = ankerl::unordered_dense::map<u64, WorldTextureSlot>;

enum class NormalEncoding : u8 { None, XYZ, XY };

struct CharacterShadowQuadParams {
    Vec2 foot_px{};
    f32 radius_px = 0.0f;
    f32 height_px = 0.0f;
    f32 opacity_scale = 1.0f;
    f32 contact_y_aspect = 0.45f;
    UVec2 viewport{};
    f32 depth = 0.0f;
    u64 entity_id = 0u;
    f32 dt_sec = 0.0f;
    f32 cast_radius_px = 0.0f;
    f32 altitude = 0.0f;
    bool grounded = true;
};

inline constexpr u32 kParticleAtlasCols = 3u;
inline constexpr u32 kParticleAtlasRows = 3u;
inline constexpr u32 kParticleAtlasCellSize = 64u;
inline constexpr u32 kParticleAtlasWidth = kParticleAtlasCols * kParticleAtlasCellSize;
inline constexpr u32 kParticleAtlasHeight = kParticleAtlasRows * kParticleAtlasCellSize;

void BuildProceduralParticleAtlasRgba8(std::vector<byte>& out_rgba, u32& out_w, u32& out_h);

[[nodiscard]] constexpr u32 ResolveParticleAtlasCell(ParticleKind kind) noexcept {
    switch (kind) {
    case ParticleKind::Rain:
    case ParticleKind::DesertSand:
        return 1u;
    case ParticleKind::StarGlimmer:
    case ParticleKind::ArcaneSpark:
        return 2u;
    case ParticleKind::ImpactRing:
    case ParticleKind::SacredSigil:
    case ParticleKind::SoundWave:
    case ParticleKind::RainSplash:
        return 3u;
    case ParticleKind::CrystalSparkle:
    case ParticleKind::IceShard:
    case ParticleKind::ShieldHex:
        return 4u;
    case ParticleKind::SlashArc:
    case ParticleKind::ClawRend:
    case ParticleKind::LightningBolt:
        return 5u;
    case ParticleKind::FlameCinder:
    case ParticleKind::LightBeam:
    case ParticleKind::VoidWisp:
        return 6u;
    case ParticleKind::LeafPetal:
    case ParticleKind::StatusSpiral:
        return 7u;
    case ParticleKind::WindWisp:
        return 8u;
    default:
        return 0u;
    }
}

void SortSceneBatches(Scene& scene);
void MergeAdjacentCompatibleBatches(Scene& scene);
void EmitDirectedShadowQuad(Scene& scene, Vec2 foot_px, f32 radius_px, Vec2 dir_2d, f32 length_px, Vec4 color,
                            UVec2 viewport, f32 depth = 0.0f);
void EmitCharacterShadowQuads(Scene& scene, const CharacterShadowQuadParams& params,
                              const WorldLightingState& lighting);

[[nodiscard]] WorldCameraBasis BuildWorldCameraBasis(const sim::SceneCamera& cam, UVec2 viewport) noexcept;
[[nodiscard]] ModelMatrix4 NormalizeModelTransform(const ModelMatrix4& raw) noexcept;
[[nodiscard]] WorldCameraUniform BuildWorldCameraUniform(const WorldCameraBasis& cam, Vec2 uv_scale,
                                                         const ModelMatrix4& model) noexcept;
void FillRetainedMeshVertices(const sim::SceneMesh& mesh, std::vector<Vertex>& out);
[[nodiscard]] TextureHandle LookupWorldTexture(const WorldTextureMap& map, u64 id, UVec2* out_size = nullptr,
                                               PaletteBinding palette = {}) noexcept;
enum class TextureSync : core::u8 { Failed, Unchanged, Uploaded };
[[nodiscard]] TextureSync SyncWorldTextures(Device& device, WorldTextureMap& cache, const sim::RenderFrameOutput& frame,
                                            const sim::HostBridge* retained_bridge = nullptr);
void AppendWorldGeometry(Scene& scene, const sim::RenderFrameOutput& frame, UVec2 viewport,
                         const WorldTextureMap& world_textures);
struct SpriteCompositionContext {
    const modding::SpriteExtensionRegistry* registry = nullptr;
    const modding::SpriteExtensionScriptHook* script_hook = nullptr;
    u32 area_id = 0u;
    f64 anim_time_sec = 0.0;
};

void AppendWorldGeometryWithBasis(Scene& scene, const sim::RenderFrameOutput& frame, const WorldCameraBasis& cam,
                                  bool has_cam, const WorldTextureMap& world_textures,
                                  const WorldLightingState* lighting = nullptr,
                                  const SpriteCompositionContext* sprite_comp = nullptr);

bool Capture(Device& device, const Texture& target, cstr path);

} // namespace client::internal
