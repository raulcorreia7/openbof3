#pragma once

#include <engine/client/render/renderer.hpp>
#include <engine/client/render/world_lighting.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/quad_geometry.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <limits>
#include <vector>

namespace core {
class JobSystem;
}

namespace rhi {
class ShaderCache;
}

namespace client {
class VisualFxSystem;
class WeatherParticlePool;
} // namespace client

namespace client::internal {

using core::byte;
using core::cstr;
using core::FrameArena;
using core::i32;
using core::JobSystem;
using core::Opt;
using core::Rect;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;
using core::Vec3;
using core::Vec4;
using rhi::BlendState;
using rhi::BufferHandle;
using rhi::CommandListHandle;
using rhi::Device;
using rhi::PipelineHandle;
using rhi::SamplerHandle;
using rhi::ScissorRect;
using rhi::ShaderCache;
using rhi::TextureFormat;
using rhi::TextureHandle;
using rhi::Viewport;
using core::literals::operator""_id;

inline constexpr u32 kFontSize = 36;
inline constexpr usize kTriangleVertexCount = 3u;

struct Vertex {
    Vec3 position;
    Vec2 texel;
    Vec4 color;
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

inline constexpr usize kMaxBufferBytes = std::numeric_limits<u32>::max();
inline constexpr usize kMaxQuadVertexCapacity = kMaxBufferBytes / (core::kQuadVertexCount * sizeof(Vertex));
inline constexpr usize kMaxQuadIndexCapacity = kMaxBufferBytes / (core::kQuadTriangleIndexCount * sizeof(u32));
inline constexpr usize kMaxIndexedQuadCapacity = std::min(kMaxQuadVertexCapacity, kMaxQuadIndexCapacity);

inline constexpr i32 kUiOverlayMinLayer = 10;
inline constexpr usize kUiPipelineCount = 8u;

struct CompiledSceneShaders {
    std::vector<byte> vertex;
    std::vector<byte> world_vertex;
    std::vector<byte> world_frag_normal;
    std::vector<byte> world_frag_cutout;
    std::vector<byte> world_frag_flash;
    std::vector<byte> world_frag_flash_cutout;
    std::vector<byte> world_frag_hd_normal;
    std::vector<byte> world_frag_hd_cutout;
    std::vector<byte> world_frag_hd_flash;
    std::vector<byte> world_frag_hd_flash_cutout;
    std::vector<byte> frag_normal;
    std::vector<byte> frag_cutout;
    std::vector<byte> frag_flash;
    std::vector<byte> frag_flash_cutout;
    std::vector<byte> frag_mask;
    std::vector<byte> frag_mask_cutout;
    std::vector<byte> frag_present;
    std::vector<byte> frag_hd_normal;
    std::vector<byte> frag_hd_cutout;
    std::vector<byte> frag_hd_flash;
    std::vector<byte> frag_hd_flash_cutout;
    std::vector<byte> frag_hd_mask;
    std::vector<byte> frag_hd_mask_cutout;
    std::vector<byte> fullscreen_vert;
    std::vector<byte> frag_bloom_extract;
    std::vector<byte> frag_bloom_blur;
    std::vector<byte> frag_hd2d_composite;
};

[[nodiscard]] constexpr usize PipelineIndex(BlendState blend, bool depth_test, bool depth_write,
                                            bool solid_flash) noexcept {
    usize blend_idx = 0u;
    switch (blend) {
    case BlendState::Alpha:
    case BlendState::PremultipliedAlpha:
        blend_idx = 0u;
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        blend_idx = 1u;
        break;
    case BlendState::Subtractive:
        blend_idx = 2u;
        break;
    }
    return (((blend_idx * 2u + (depth_test ? 1u : 0u)) * 2u + (depth_write ? 1u : 0u)) * 2u) + (solid_flash ? 1u : 0u);
}

[[nodiscard]] constexpr usize UiPipelineIndex(BlendState blend, bool solid_flash) noexcept {
    usize blend_idx = 0u;
    switch (blend) {
    case BlendState::Alpha:
        blend_idx = 0u;
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        blend_idx = 1u;
        break;
    case BlendState::Subtractive:
        blend_idx = 2u;
        break;
    case BlendState::PremultipliedAlpha:
        blend_idx = 3u;
        break;
    }
    return (blend_idx * 2u) + (solid_flash ? 1u : 0u);
}

[[nodiscard]] constexpr BlendState ToRhiBlend(sim::BlendMode blend) noexcept {
    switch (blend) {
    case sim::BlendMode::Alpha:
        return BlendState::Alpha;
    case sim::BlendMode::Additive:
    case sim::BlendMode::QuarterAdditive:
        return BlendState::Additive;
    case sim::BlendMode::Subtractive:
        return BlendState::Subtractive;
    }
    return BlendState::Alpha;
}

Opt<CompiledSceneShaders> CompileSceneShaders(PresentationFilter filter, rhi::ShaderCache& cache,
                                              StrView shader_override_dir = {}, Str* error_out = nullptr,
                                              core::JobSystem* jobs = nullptr);

struct WorldShaderBlobs {
    std::vector<byte> vertex;
    std::vector<byte> frag_normal;
    std::vector<byte> frag_cutout;
    std::vector<byte> frag_flash;
    std::vector<byte> frag_flash_cutout;
    std::vector<byte> frag_hd_normal;
    std::vector<byte> frag_hd_cutout;
    std::vector<byte> frag_hd_flash;
    std::vector<byte> frag_hd_flash_cutout;
};

struct MaskShaderBlobs {
    std::vector<byte> vertex;
    std::vector<byte> frag_mask;
    std::vector<byte> frag_mask_cutout;
    std::vector<byte> frag_hd_mask;
    std::vector<byte> frag_hd_mask_cutout;
};

struct WorldCameraBasis {
    Vec3 target{0.0f};
    Vec3 eye{0.0f, 0.0f, 12.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 distance = 12.0f;
    f32 focal_x = 1.6f;
    f32 focal_y = 1.6f * (4.0f / 3.0f);
    f32 half_focal_x = 0.8f;
    f32 half_focal_y = 0.8f * (4.0f / 3.0f);
    f32 near_plane = 0.05f;
    f32 far_plane = 500.0f;
    f32 inv_depth_span = 500.0f / (500.0f - 0.05f);
};

inline constexpr usize kMat4ElementCount = 16u;
using ModelMatrix4 = std::array<f32, kMat4ElementCount>;

struct alignas(16) WorldCameraUniform {
    Vec4 eye_and_focal_x{};
    Vec4 right_and_focal_y{};
    Vec4 up_and_near{};
    Vec4 forward_and_far{};
    Vec4 uv_scale{1.0f, 1.0f, 0.0f, 0.0f};
    ModelMatrix4 model{};
};

static_assert(sizeof(WorldCameraUniform) == 144u);

struct ProjectedSprite {
    Vec3 tl{};
    Vec3 tr{};
    Vec3 br{};
    Vec3 bl{};
    Vec2 uv_min{};
    Vec2 uv_max{};
    Vec4 color{};
    TextureHandle tex{};
    TextureHandle brightmap{};
    f32 sort_depth = 0.0f;
    i32 layer = 2;
    sim::BlendMode blend = sim::BlendMode::Alpha;
    bool depth_test = true;
    bool depth_write = false;
    bool flash = false;
    bool has_scissor = false;
    ScissorRect scissor{};
};

struct RetainedDrawItem {
    u64 mesh_handle = 0u;
    Vec2 uv_scale{1.0f, 1.0f};
    std::array<f32, 16> model{};
};

inline constexpr usize kInvalidRetainedDraw = std::numeric_limits<usize>::max();

struct PipelineCreateDesc {
    TextureFormat color_format = TextureFormat::RGBA8Unorm;
    TextureFormat depth_format = TextureFormat::D32Float;
    BlendState blend_state = BlendState::Alpha;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    bool present_nearest = false;
    bool alpha_mask = false;
    bool hdr = false;
};

struct FullscreenPostPipelineDesc {
    Span<const byte> vertex_spirv{};
    Span<const byte> fragment_spirv{};
    TextureFormat format = TextureFormat::RGBA8Unorm;
    u32 num_samplers = 1u;
    u32 num_fragment_uniforms = 1u;
    cstr debug_name = "post_pass";
};

struct SceneBeginDesc {
    i32 layer = 0;
    TextureHandle image{};
    sim::BlendMode blend = sim::BlendMode::Alpha;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    bool indexed_quads = false;
    TextureHandle brightmap{};
    bool has_scissor = false;
    ScissorRect scissor{};
};

inline constexpr usize kSceneMaxLocalLights = 3u;

struct SceneLocalLightBlock {
    std::array<Vec4, kSceneMaxLocalLights> pos_radius{};
    std::array<Vec4, kSceneMaxLocalLights> color_intensity{};
    u32 count = 0u;
};

PipelineHandle CreatePipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateUiPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateMaskPipeline(Device& device, const MaskShaderBlobs& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreatePresentTargetPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format);
PipelineHandle CreateHdPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateWorldPipeline(Device& device, const WorldShaderBlobs& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateFullscreenPostPipeline(Device& device, const FullscreenPostPipelineDesc& cfg);

struct TextureAssetKey {
    u64 asset_id = 0u;
    u64 generation = 0u;

    constexpr bool operator==(const TextureAssetKey&) const noexcept = default;
    [[nodiscard]] constexpr bool Valid() const noexcept { return asset_id != 0u; }
};

struct Texture {
    TextureHandle handle{};
    UVec2 size{};
    TextureFormat format = TextureFormat::RGBA8Unorm;
    TextureAssetKey cached_key{};

    bool Resize(Device& device, UVec2 extent, bool target, TextureFormat next_format = TextureFormat::RGBA8Unorm);
    bool Upload(Device& device, const sim::RenderImage& image);
    bool UploadAsset(Device& device, TextureAssetKey key, UVec2 extent, ByteSpan data,
                     TextureFormat next_format = TextureFormat::RGBA8Unorm);
};

struct Glyph {
    Vec2 origin;
    Vec2 size;
    Vec2 bearing;
};

class GlyphAtlas {
public:
    bool Load(cstr path);
    Opt<Glyph> Find(u32 id, u32 font_index = 0);
    bool Upload(Device& device);
    [[nodiscard]] bool IsR8Mask() const noexcept { return m_use_r8_format; }

    TextShaper shaper;
    Texture texture;

private:
    static constexpr u32 kWidth = 1024;
    static constexpr u32 kInitialHeight = 128;
    static constexpr u8 kWhiteChannel = 255u;
    u32 m_height = kInitialHeight;
    u32 m_x = 2;
    u32 m_y = 1;
    u32 m_bottom = 1;
    u32 m_dirty_y_min = 0u;
    u32 m_dirty_y_max = 1u;
    bool m_dirty = true;
    bool m_full_upload = true;
    bool m_use_r8_format = true;
    ankerl::unordered_dense::map<u64, Glyph> m_glyphs;
    std::vector<u8> m_pixels = std::vector<u8>(static_cast<usize>(kWidth) * m_height, 0u);
};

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
    i32 suborder = 0;
    bool use_nearest_sampler = false;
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
    if (a.indexed_quads != b.indexed_quads || a.start + a.count != b.start) return false;
    if (a.layer != b.layer || a.suborder != b.suborder) return false;
    if (a.image != b.image || a.brightmap != b.brightmap) return false;
    if (a.use_nearest_sampler != b.use_nearest_sampler) return false;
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

struct Scene {
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;
    std::vector<Vertex> quad_vertices;
    std::vector<Vertex> static_vertices;
    std::vector<Batch> static_batches;
    std::vector<RetainedDrawItem> retained_draws;
    std::vector<ProjectedSprite> projected_sprites;
    SceneLocalLightBlock local_lights{};
    u64 cached_static_hash = 0u;
    u64 cached_static_handle_hash = 0u;
    u64 static_geometry_generation = 0u;
    u64 cached_static_generation = 0u;
    u64 static_hash_skips = 0u;
    usize cached_static_count = 0u;
    u32 next_batch_order = 0u;
    bool static_vb_dirty = true;
    bool static_geometry_dirty = true;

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
    void Begin(const SceneBeginDesc& desc);
    void BeginQuads(i32 layer, TextureHandle image = {}, sim::BlendMode blend = sim::BlendMode::Alpha,
                    bool has_scissor = false, ScissorRect scissor = {});
    void Rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel = {0.5f, 0.5f}, Vec2 extent = {});
    bool Label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached);
    bool Geometry(const sim::RenderFrameOutput& frame, Span<Texture> images);
    void AppendFxGeometry(const VisualFxSystem& fx, WeatherParticlePool& pool, UVec2 viewport,
                          const WorldLightingState* lighting = nullptr);
};

void SortSceneBatches(Scene& scene);
void MergeAdjacentCompatibleBatches(Scene& scene);

struct WorldTextureSlot {
    Texture texture;
    u64 revision = 0u;
    bool nearest = true;
    bool seen = false;
};

[[nodiscard]] WorldCameraBasis BuildWorldCameraBasis(const sim::SceneCamera& cam, UVec2 viewport) noexcept;
[[nodiscard]] std::array<f32, 16> NormalizeModelTransform(const std::array<f32, 16>& raw) noexcept;
[[nodiscard]] WorldCameraUniform BuildWorldCameraUniform(const WorldCameraBasis& cam, Vec2 uv_scale,
                                                         const std::array<f32, 16>& model) noexcept;
void FillRetainedMeshVertices(const sim::SceneMesh& mesh, std::vector<Vertex>& out);
[[nodiscard]] TextureHandle LookupWorldTexture(const ankerl::unordered_dense::map<u64, WorldTextureSlot>& map, u64 id,
                                               UVec2* out_size = nullptr) noexcept;
bool SyncWorldTextures(Device& device, ankerl::unordered_dense::map<u64, WorldTextureSlot>& cache,
                       Span<const sim::SceneTexture> uploads);
void AppendWorldGeometry(Scene& scene, const sim::RenderFrameOutput& frame, UVec2 viewport,
                         const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures);
void AppendWorldGeometryWithBasis(Scene& scene, const sim::RenderFrameOutput& frame, const WorldCameraBasis& cam,
                                  bool has_cam,
                                  const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures,
                                  const WorldLightingState* lighting = nullptr);

[[nodiscard]] constexpr UVec2 ClampRenderExtentToLimit(UVec2 extent, u32 max_dim) noexcept {
    if (max_dim == 0u || (extent.x <= max_dim && extent.y <= max_dim)) return extent;
    if (extent.x >= extent.y) {
        const u64 scaled_h = (static_cast<u64>(extent.y) * max_dim) / extent.x;
        return UVec2{max_dim, static_cast<u32>(std::max<u64>(1u, scaled_h))};
    }
    const u64 scaled_w = (static_cast<u64>(extent.x) * max_dim) / extent.y;
    return UVec2{static_cast<u32>(std::max<u64>(1u, scaled_w)), max_dim};
}

bool Capture(Device& device, const Texture& target, cstr path);

} // namespace client::internal
