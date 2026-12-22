#pragma once

#include <engine/base/quad_geometry.hpp>
#include <engine/client/ui.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../renderer.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <limits>
#include <vector>

namespace core {
class JobSystem;
}

namespace slang {
class ShaderCache;
}

namespace client::detail {

using namespace core;
using namespace rhi;
using namespace core::literals;

inline constexpr u32 font_size = 36;
inline constexpr usize kTriangleVertexCount = 3u;

struct Vertex {
    Vec3 position;
    Vec2 texel;
    Vec4 color;
};

inline constexpr usize kMaxBufferBytes = std::numeric_limits<u32>::max();
inline constexpr usize kMaxQuadVertexCapacity = kMaxBufferBytes / (core::kQuadVertexCount * sizeof(Vertex));
inline constexpr usize kMaxQuadIndexCapacity = kMaxBufferBytes / (core::kQuadTriangleIndexCount * sizeof(u32));
inline constexpr usize kMaxIndexedQuadCapacity = std::min(kMaxQuadVertexCapacity, kMaxQuadIndexCapacity);

struct CompiledSceneShaders {
    std::vector<byte> vertex;
    std::vector<byte> frag_normal;
    std::vector<byte> frag_cutout;
    std::vector<byte> frag_flash;
    std::vector<byte> frag_flash_cutout;
    std::vector<byte> frag_present;
};

[[nodiscard]] constexpr usize pipeline_index(BlendState blend, bool depth_test, bool depth_write,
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
    }
    return (((blend_idx * 2u + (depth_test ? 1u : 0u)) * 2u + (depth_write ? 1u : 0u)) * 2u) + (solid_flash ? 1u : 0u);
}

[[nodiscard]] constexpr BlendState to_rhi_blend(sim::BlendMode blend) noexcept {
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

Opt<CompiledSceneShaders> compile_scene_shaders(PresentationFilter filter, slang::ShaderCache& cache,
                                                StrView shader_override_dir = {}, Str* error_out = nullptr,
                                                core::JobSystem* jobs = nullptr);
PipelineHandle create_pipeline(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                               BlendState blend_state, bool depth_test, bool depth_write, bool solid_flash,
                               bool present_nearest = false);

struct Texture {
    TextureHandle handle{};
    UVec2 size{};
    const byte* resident = nullptr;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_hash = false;

    bool resize(Device& device, UVec2 extent, bool target);
    bool upload(Device& device, const sim::RenderImage& image);
};

struct Glyph {
    Vec2 origin;
    Vec2 size;
    Vec2 bearing;
};

class GlyphAtlas {
public:
    bool load(cstr path);
    Opt<Glyph> find(u32 id, u32 font_index = 0);
    bool upload(Device& device);

    TextShaper shaper;
    Texture texture;

private:
    static constexpr u32 width = 1024;
    u32 height = 128;
    u32 x = 2;
    u32 y = 1;
    u32 bottom = 1;
    bool dirty = true;
    ankerl::unordered_dense::map<u64, Glyph> glyphs;
    using Pixel = std::array<u8, 4>;
    std::vector<Pixel> pixels{static_cast<usize>(width) * height, Pixel{255, 255, 255, 0}};
};

struct Batch {
    u32 layer;
    TextureHandle image;
    usize start;
    usize count;
    bool use_static_vb = false;
    bool indexed_quads = false;
    sim::BlendMode blend = sim::BlendMode::Alpha;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    bool present_image = false;
    u32 order = 0u;
    Vec4 viewport_rect{};
};

struct Scene {
    // Per-frame scratch-backed views (allocated from FrameArena in prepare(), 0 heap allocs steady-state).
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;
    std::vector<Vertex> quad_vertices;
    std::vector<Vertex> static_vertices;
    std::vector<Batch> static_batches;
    u64 cached_static_hash = 0u;
    usize cached_static_count = 0u;
    u32 next_batch_order = 0u;
    bool static_vb_dirty = true;

    struct Caption {
        Str text;
        ShapedRun run;
    };
    std::vector<Caption> captions;

    [[nodiscard]] bool empty() const noexcept {
        return vertices.empty() && static_vertices.empty() && quad_vertices.empty();
    }
    void begin(u32 layer, TextureHandle image = {}, sim::BlendMode blend = sim::BlendMode::Alpha,
               bool depth_test = false, bool depth_write = false, bool solid_flash = false, bool indexed_quads = false);
    void begin_quads(u32 layer, TextureHandle image = {}, sim::BlendMode blend = sim::BlendMode::Alpha);
    void rect(Vec2 pos, Vec2 size, Vec4 color, Vec2 texel = {0.5f, 0.5f}, Vec2 extent = {});
    bool label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached);
    bool geometry(const sim::RenderFrameOutput& frame, Span<Texture> images);
};

bool capture(Device& device, const Texture& target, cstr path);

} // namespace client::detail
