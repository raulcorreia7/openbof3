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
struct DecodedTextureMip;
class JobSystem;
} // namespace core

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

inline constexpr u32 kFontSize = 36u;
inline constexpr usize kTriangleVertexCount = 3u;
inline constexpr i32 kUiOverlayMinLayer = 10;
inline constexpr usize kScenePipelineCount = 32u;
inline constexpr usize kUiPipelineCount = 8u;
inline constexpr usize kMat4ElementCount = 16u;
inline constexpr usize kInvalidRetainedDraw = std::numeric_limits<usize>::max();
inline constexpr usize kInvalidWorldMesh = std::numeric_limits<usize>::max();

// Canonical DrawMeta draw-ID tagging and Batch::suborder ordering bits shared across scene passes.
inline constexpr u64 kDrawIdLow48Mask = 0x0000'FFFF'FFFF'FFFFULL;
inline constexpr u64 kDrawIdPayloadMask = (1ULL << 60u) - 1ULL;
inline constexpr u64 kSpriteDrawIdTag = 1ULL << 60u;
inline constexpr u64 kDynamicMeshDrawIdTag = 1ULL << 61u;
inline constexpr u64 kRetainedMeshDrawIdTag = 1ULL << 62u;
inline constexpr u64 kMeshDrawIdTagMask = kDynamicMeshDrawIdTag | kRetainedMeshDrawIdTag;
inline constexpr u8 kDrawMetaRenderClassUnclassified = 0u;
inline constexpr u8 kDrawMetaRenderClassTerrain = 1u;
inline constexpr u8 kDrawMetaRenderClassRaisedProp = 2u;
inline constexpr u8 kDrawMetaRenderClassActor = 3u;
inline constexpr u8 kDrawMetaRenderClassEffect = 4u;
inline constexpr u8 kDrawMetaRenderClassWater = 5u;
inline constexpr i32 kSuborderShadowBit = 1 << 28;
inline constexpr i32 kSuborderPreserveReceiverBit = 1 << 29;

using ModelMatrix4 = std::array<f32, kMat4ElementCount>;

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

[[nodiscard]] constexpr usize PipelineIndex(BlendState blend, bool depth_test, bool depth_write,
                                            bool solid_flash) noexcept {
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
    return (((blend_idx * 2u + (depth_test ? 1u : 0u)) * 2u + (depth_write ? 1u : 0u)) * 2u) + (solid_flash ? 1u : 0u);
}

static_assert(PipelineIndex(BlendState::PremultipliedAlpha, false, false, false) !=
              PipelineIndex(BlendState::Alpha, false, false, false));
static_assert(PipelineIndex(BlendState::PremultipliedAlpha, true, true, true) < kScenePipelineCount);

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
    case sim::BlendMode::PremultipliedAlpha:
        return BlendState::PremultipliedAlpha;
    }
    return BlendState::Alpha;
}

// Quarter-additive routes through the additive GPU pipeline with 0.25x source alpha for uniform driver behavior.
[[nodiscard]] constexpr Vec4 ApplyBlendColor(Vec4 rgba, sim::BlendMode blend) noexcept {
    constexpr f32 kQuarterAlpha = 0.25f;
    if (blend == sim::BlendMode::QuarterAdditive) rgba.w *= kQuarterAlpha;
    return rgba;
}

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
    usize source_world_mesh = kInvalidWorldMesh;
};

struct RetainedDrawItem {
    u64 mesh_handle = 0u;
    BufferHandle vb{};
    BufferHandle ib{};
    u32 vertex_count = 0u;
    u32 index_count = 0u;
    Vec2 uv_scale{1.0f, 1.0f};
    ModelMatrix4 model{};
    bool has_indices = false;
};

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
    usize source_world_mesh = kInvalidWorldMesh;
    Opt<bool> use_nearest_sampler{};
    bool use_repeat_sampler = false;
};

struct SceneLocalLightBlock {
    std::vector<Vec4> pos_radius{};
    std::vector<Vec4> color_intensity{};
    u32 count = 0u;

    void Clear() noexcept {
        pos_radius.clear();
        color_intensity.clear();
        count = 0u;
    }

    void Push(Vec4 pr, Vec4 ci) {
        pos_radius.push_back(pr);
        color_intensity.push_back(ci);
        count = static_cast<u32>(pos_radius.size());
    }
};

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
    u32 mip_levels = 1u;
    TextureAssetKey cached_key{};
    bool repeat = false;
    bool pixel_art = false;

    bool Resize(Device& device, UVec2 extent, bool target, TextureFormat next_format = TextureFormat::RGBA8Unorm,
                u32 levels = 1u);
    bool Upload(Device& device, const sim::RenderImage& image);
    bool UploadAsset(Device& device, TextureAssetKey key, UVec2 extent, ByteSpan data,
                     TextureFormat next_format = TextureFormat::RGBA8Unorm,
                     Span<const core::DecodedTextureMip> additional_mips = {});
};

struct Glyph {
    Vec2 origin;
    Vec2 size;
    Vec2 bearing;
};

class GlyphAtlas {
public:
    void ConfigureMaxTextureDim(u32 max_dim) noexcept;
    Opt<Glyph> Find(u32 id, u32 font_index = 0);
    bool Upload(Device& device);
    [[nodiscard]] bool IsR8Mask() const noexcept { return m_use_r8_format; }
    [[nodiscard]] u32 Width() const noexcept { return m_width; }

    TextShaper shaper;
    Texture texture;

private:
    static constexpr u32 kDefaultWidth = 1024u;
    static constexpr u32 kMaxWidth = 4096u;
    static constexpr u32 kInitialHeight = 128u;
    static constexpr u8 kWhiteChannel = 255u;
    u32 m_width = kDefaultWidth;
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
    std::vector<u8> m_pixels = std::vector<u8>(static_cast<usize>(kDefaultWidth) * m_height, 0u);
};

Opt<CompiledSceneShaders> CompileSceneShaders(PresentationFilter filter, rhi::ShaderCache& cache,
                                              StrView shader_override_dir = {}, Str* error_out = nullptr,
                                              core::JobSystem* jobs = nullptr);
PipelineHandle CreatePipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateUiPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateMaskPipeline(Device& device, const MaskShaderBlobs& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreatePresentTargetPipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format);
PipelineHandle CreateHdPipeline(Device& device, const CompiledSceneShaders& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateWorldPipeline(Device& device, const WorldShaderBlobs& shaders, const PipelineCreateDesc& cfg);
PipelineHandle CreateFullscreenPostPipeline(Device& device, const FullscreenPostPipelineDesc& cfg);

[[nodiscard]] constexpr UVec2 ClampRenderExtentToLimit(UVec2 extent, u32 max_dim) noexcept {
    if (max_dim == 0u || (extent.x <= max_dim && extent.y <= max_dim)) return extent;
    if (extent.x >= extent.y) {
        const u64 scaled_h = (static_cast<u64>(extent.y) * max_dim) / extent.x;
        return UVec2{max_dim, static_cast<u32>(std::max<u64>(1u, scaled_h))};
    }
    const u64 scaled_w = (static_cast<u64>(extent.x) * max_dim) / extent.y;
    return UVec2{static_cast<u32>(std::max<u64>(1u, scaled_w)), max_dim};
}

} // namespace client::internal
