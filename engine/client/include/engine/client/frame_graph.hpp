#pragma once

// Declarative FrameGraph DAG (lifetime aliasing, barrier derivation, dead-pass culling)
// and baseline HD-2D render pipeline (3D terrain + depth-sorted billboards + AgX HDR tone-mapping).

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/rhi/rhi.hpp>

#include <functional>
#include <utility>
#include <vector>

namespace client {

using namespace core;
using core::Str;

struct FGResourceHandle {
    u32 index = ~0u;

    [[nodiscard]] constexpr bool valid() const noexcept { return index != ~0u; }
    constexpr auto operator<=>(const FGResourceHandle&) const noexcept = default;
};

enum class FGAccess : u8 {
    Read = 0,
    Write,
    ReadWrite,
};

struct FGPassDesc {
    Str name;
    std::vector<std::pair<FGResourceHandle, FGAccess>> accesses;
    bool side_effect = false;
    std::function<void(rhi::Device&, rhi::CommandListHandle)> execute;
};

struct FGCompileResult {
    std::vector<u32> execution_order;
    u32 culled_passes = 0;
    u32 derived_barriers = 0;
    u32 aliased_resources = 0;
};

class FrameGraph {
public:
    FrameGraph() = default;

    [[nodiscard]] FGResourceHandle create_texture(const rhi::TextureDesc& desc);
    void add_pass(FGPassDesc pass);

    [[nodiscard]] FGCompileResult compile();
    [[nodiscard]] rhi::FrameStats execute(rhi::Device& device);

    [[nodiscard]] rhi::TextureHandle physical_texture(FGResourceHandle h) const noexcept;
    void reset();

private:
    struct ResourceNode {
        rhi::TextureDesc desc;
        u32 first_pass = ~0u;
        u32 last_pass = 0;
        u32 physical_slot = ~0u;
        rhi::ResourceState tracked_state = rhi::ResourceState::Undefined;
    };

    struct PassBarrier {
        u32 pass_idx = 0;
        u32 resource_idx = 0;
        rhi::ResourceState before = rhi::ResourceState::Undefined;
        rhi::ResourceState after = rhi::ResourceState::Common;
    };

    std::vector<ResourceNode> resources_;
    std::vector<FGPassDesc> passes_;
    FGCompileResult compiled_{};
    std::vector<PassBarrier> barriers_;
    std::vector<rhi::TextureHandle> physical_textures_;
    bool is_compiled_ = false;
};

// Baseline HD-2D submission structures (zero fixed caps).
struct MeshInstance {
    Mat4 world{1.0f};
    u32 vertex_count = 0;
    rhi::PipelineHandle pipeline{};
};

struct SpriteInstance {
    Vec3 world_pos{0.0f};
    Vec2 size{1.0f, 1.0f};
    f32 camera_depth = 0.0f;
    u32 bindless_texture = 0;
};

struct Hd2dSceneSubmission {
    std::vector<MeshInstance> terrain_meshes;
    std::vector<SpriteInstance> billboard_sprites;
    rhi::PipelineHandle sprite_pipeline{};
    rhi::PipelineHandle agx_pipeline{};
    u32 target_width = 1920;
    u32 target_height = 1080;
};

enum class TonemapOperator : u8 {
    AgX = 0,
    ACES,
    None,
};

struct TonemapParams {
    TonemapOperator op = TonemapOperator::AgX;
    f32 exposure = 1.0f;
    f32 paper_white_nits = 203.0f;
    f32 max_luminance_nits = 1000.0f;
    bool hdr_output = false;
};

// AgX HDR tone-mapping curve (smooth desaturation & highlight roll-off in [0, 1]).
[[nodiscard]] Vec3 agx_tonemap(Vec3 hdr_rgb) noexcept;

// Fitted ACES filmic tone-mapping curve (monotonic, non-finite safe, [0, 1] SDR output).
[[nodiscard]] Vec3 aces_tonemap(Vec3 hdr_rgb) noexcept;

// Applies exposure and the selected tone-mapping operator.
// Handles non-finite/negative inputs safely and scales HDR extended-linear headroom when hdr_output is true.
[[nodiscard]] Vec3 apply_tonemap(Vec3 hdr_rgb, const TonemapParams& params) noexcept;

// Builds the baseline HD-2D FrameGraph (3D terrain -> depth-sorted billboards -> AgX HDR -> offscreen capture).
void build_hd2d_pipeline(FrameGraph& fg, const Hd2dSceneSubmission& scene);

} // namespace client
