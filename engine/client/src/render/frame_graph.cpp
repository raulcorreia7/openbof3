#include <engine/base/profile.hpp>
#include <engine/client/frame_graph.hpp>

#include <algorithm>
#include <cmath>
#include <queue>

namespace client {

namespace {

[[nodiscard]] rhi::ResourceState state_for_access(FGAccess access, rhi::TextureFormat fmt) noexcept {
    if (access == FGAccess::Read) return rhi::ResourceState::ShaderResource;
    if (fmt == rhi::TextureFormat::D32Float) return rhi::ResourceState::DepthWrite;
    return rhi::ResourceState::RenderTarget;
}

[[nodiscard]] bool formats_compatible(const rhi::TextureDesc& a, const rhi::TextureDesc& b) noexcept {
    return a.width == b.width && a.height == b.height && a.format == b.format && a.mip_levels == b.mip_levels;
}

struct LifetimeInterval {
    rhi::TextureDesc desc{};
    u32 first_pass = ~0u;
    u32 last_pass = 0;
    u32 physical_slot = ~0u;
};

[[nodiscard]] std::vector<std::vector<u32>> build_producers(const std::vector<FGPassDesc>& passes, u32 num_res) {
    const u32 num_passes = static_cast<u32>(passes.size());
    std::vector<std::vector<u32>> producers(num_passes);
    std::vector<u32> last_writer(num_res, ~0u);

    for (u32 p = 0; p < num_passes; ++p) {
        for (const auto& [res, access] : passes[p].accesses) {
            if (!res.valid() || res.index >= num_res) continue;
            const bool reads = access == FGAccess::Read || access == FGAccess::ReadWrite;
            if (reads && last_writer[res.index] != ~0u && last_writer[res.index] != p) {
                producers[p].push_back(last_writer[res.index]);
            }
            if (access == FGAccess::Write || access == FGAccess::ReadWrite) {
                last_writer[res.index] = p;
            }
        }
    }
    return producers;
}

void cull_dead_passes(const std::vector<FGPassDesc>& passes, const std::vector<std::vector<u32>>& producers,
                      std::vector<u32>& execution_order, u32& culled_passes) {
    const u32 num_passes = static_cast<u32>(passes.size());
    std::vector<bool> alive(num_passes, false);
    std::queue<u32> q;
    for (u32 p = 0; p < num_passes; ++p) {
        if (passes[p].side_effect) {
            alive[p] = true;
            q.push(p);
        }
    }
    while (!q.empty()) {
        const u32 cur = q.front();
        q.pop();
        for (const u32 prod : producers[cur]) {
            if (!alive[prod]) {
                alive[prod] = true;
                q.push(prod);
            }
        }
    }

    for (u32 p = 0; p < num_passes; ++p) {
        if (alive[p]) {
            execution_order.push_back(p);
        } else {
            ++culled_passes;
        }
    }
}

void assign_physical_slots(std::vector<LifetimeInterval>& intervals, u32& aliased_resources) {
    struct PhysicalSlot {
        rhi::TextureDesc desc;
        u32 free_after_pass = 0;
    };
    std::vector<PhysicalSlot> slots;

    for (LifetimeInterval& iv : intervals) {
        if (iv.first_pass == ~0u) continue; // unused resource

        u32 chosen_slot = ~0u;
        for (u32 s = 0; s < static_cast<u32>(slots.size()); ++s) {
            if (slots[s].free_after_pass < iv.first_pass && formats_compatible(slots[s].desc, iv.desc)) {
                chosen_slot = s;
                slots[s].free_after_pass = iv.last_pass;
                ++aliased_resources;
                break;
            }
        }
        if (chosen_slot == ~0u) {
            chosen_slot = static_cast<u32>(slots.size());
            slots.push_back(PhysicalSlot{iv.desc, iv.last_pass});
        }
        iv.physical_slot = chosen_slot;
    }
}

} // namespace

FGResourceHandle FrameGraph::create_texture(const rhi::TextureDesc& desc) {
    const u32 idx = static_cast<u32>(resources_.size());
    resources_.push_back(ResourceNode{desc, ~0u, 0u, ~0u, rhi::ResourceState::Undefined});
    is_compiled_ = false;
    return FGResourceHandle{idx};
}

void FrameGraph::add_pass(FGPassDesc pass) {
    passes_.push_back(std::move(pass));
    is_compiled_ = false;
}

FGCompileResult FrameGraph::compile() {
    compiled_ = FGCompileResult{};
    barriers_.clear();

    const u32 num_res = static_cast<u32>(resources_.size());
    if (passes_.empty()) {
        is_compiled_ = true;
        return compiled_;
    }

    // 1. Track latest writer for each resource to build producer -> consumer dependency edges.
    const auto producers = build_producers(passes_, num_res);

    // 2. Dead-pass culling via backward reachability from side-effect passes.
    cull_dead_passes(passes_, producers, compiled_.execution_order, compiled_.culled_passes);

    // 3. Compute resource lifetimes [first_pass, last_pass] and derive automatic barriers.
    for (ResourceNode& r : resources_) {
        r.first_pass = ~0u;
        r.last_pass = 0;
        r.physical_slot = ~0u;
        r.tracked_state = rhi::ResourceState::Undefined;
    }

    for (u32 order_idx = 0; order_idx < static_cast<u32>(compiled_.execution_order.size()); ++order_idx) {
        const u32 p = compiled_.execution_order[order_idx];
        for (const auto& [res, access] : passes_[p].accesses) {
            if (!res.valid() || res.index >= num_res) continue;
            ResourceNode& node = resources_[res.index];
            if (node.first_pass == ~0u) node.first_pass = order_idx;
            node.last_pass = order_idx;

            const rhi::ResourceState target_state = state_for_access(access, node.desc.format);
            if (node.tracked_state != target_state) {
                barriers_.push_back(PassBarrier{p, res.index, node.tracked_state, target_state});
                node.tracked_state = target_state;
                ++compiled_.derived_barriers;
            }
        }
    }

    // 4. Lifetime interval aliasing for non-overlapping transient textures with matching descriptors.
    std::vector<LifetimeInterval> intervals;
    intervals.reserve(num_res);
    for (const ResourceNode& node : resources_) {
        intervals.push_back(LifetimeInterval{node.desc, node.first_pass, node.last_pass, ~0u});
    }
    assign_physical_slots(intervals, compiled_.aliased_resources);
    for (u32 r = 0; r < num_res; ++r) {
        resources_[r].physical_slot = intervals[r].physical_slot;
    }

    is_compiled_ = true;
    return compiled_;
}

rhi::FrameStats FrameGraph::execute(rhi::Device& device) {
    ENGINE_PROFILE_ZONE_NAMED("frame_graph_execute");
    if (!is_compiled_) {
        (void)compile();
    }

    // Allocate physical RHI textures for aliased slots.
    u32 max_slots = 0;
    for (const ResourceNode& r : resources_) {
        if (r.physical_slot != ~0u && r.physical_slot + 1u > max_slots) {
            max_slots = r.physical_slot + 1u;
        }
    }

    physical_textures_.assign(max_slots, rhi::TextureHandle{});
    for (const ResourceNode& r : resources_) {
        if (r.physical_slot != ~0u && !physical_textures_[r.physical_slot].valid()) {
            physical_textures_[r.physical_slot] = device.create_texture(r.desc);
        }
    }

    const rhi::CommandListHandle cmd = device.begin_command_list();

    for (const u32 p : compiled_.execution_order) {
        for (const PassBarrier& b : barriers_) {
            if (b.pass_idx == p) {
                const rhi::TextureHandle phys = physical_texture(FGResourceHandle{b.resource_idx});
                if (phys.valid()) {
                    device.cmd_barrier(cmd, rhi::Barrier{phys, b.before, b.after});
                }
            }
        }

        if (passes_[p].execute) {
            passes_[p].execute(device, cmd);
        }
    }

    rhi::FrameStats stats = device.submit(cmd);

    // Release transient physical textures.
    for (const rhi::TextureHandle h : physical_textures_) {
        if (h.valid()) device.destroy_texture(h);
    }
    physical_textures_.clear();

    return stats;
}

rhi::TextureHandle FrameGraph::physical_texture(FGResourceHandle h) const noexcept {
    if (!h.valid() || h.index >= resources_.size()) return {};
    const u32 slot = resources_[h.index].physical_slot;
    if (slot == ~0u || slot >= physical_textures_.size()) return {};
    return physical_textures_[slot];
}

void FrameGraph::reset() {
    resources_.clear();
    passes_.clear();
    barriers_.clear();
    physical_textures_.clear();
    compiled_ = FGCompileResult{};
    is_compiled_ = false;
}

namespace {

constexpr f32 kMaxFiniteHdrChannel = 65504.0f; // Max finite IEEE 754 binary16 value (RGBA16Float).
constexpr f32 kInvSrgbGamma = 1.0f / 2.2f;
constexpr f32 kDefaultPaperWhiteNits = 203.0f;
constexpr f32 kDefaultMaxLuminanceNits = 1000.0f;
constexpr f32 kAcesA = 2.51f;
constexpr f32 kAcesB = 0.03f;
constexpr f32 kAcesC = 2.43f;
constexpr f32 kAcesD = 0.59f;
constexpr f32 kAcesE = 0.14f;

[[nodiscard]] f32 sanitize_hdr_channel(f32 v) noexcept {
    if (std::isnan(v) || v <= 0.0f) return 0.0f;
    if (!std::isfinite(v)) return kMaxFiniteHdrChannel;
    return v;
}

[[nodiscard]] Vec3 sanitize_hdr(Vec3 rgb) noexcept {
    return Vec3{sanitize_hdr_channel(rgb.x), sanitize_hdr_channel(rgb.y), sanitize_hdr_channel(rgb.z)};
}

[[nodiscard]] f32 aces_channel(f32 x) noexcept {
    const f32 num = x * (kAcesA * x + kAcesB);
    const f32 den = x * (kAcesC * x + kAcesD) + kAcesE;
    return std::clamp(num / den, 0.0f, 1.0f);
}

[[nodiscard]] Vec3 agx_inset_rolloff(Vec3 safe_rgb, f32 peak_scale) noexcept {
    const f32 luma = 0.2126f * safe_rgb.x + 0.7152f * safe_rgb.y + 0.0722f * safe_rgb.z;
    const f32 desat = std::clamp(luma / (luma + 2.5f * peak_scale), 0.0f, 0.35f);
    const Vec3 inset = glm::mix(safe_rgb, Vec3{luma}, desat);
    return Vec3{
        std::clamp((inset.x / (inset.x + peak_scale)) * peak_scale, 0.0f, peak_scale),
        std::clamp((inset.y / (inset.y + peak_scale)) * peak_scale, 0.0f, peak_scale),
        std::clamp((inset.z / (inset.z + peak_scale)) * peak_scale, 0.0f, peak_scale),
    };
}

} // namespace

Vec3 agx_tonemap(Vec3 hdr_rgb) noexcept {
    // AgX-inspired smooth highlight roll-off with gentle highlight desaturation in [0, 1].
    const Vec3 mapped = agx_inset_rolloff(sanitize_hdr(hdr_rgb), 1.0f);
    return Vec3{
        std::pow(mapped.x, kInvSrgbGamma),
        std::pow(mapped.y, kInvSrgbGamma),
        std::pow(mapped.z, kInvSrgbGamma),
    };
}

Vec3 aces_tonemap(Vec3 hdr_rgb) noexcept {
    const Vec3 safe = sanitize_hdr(hdr_rgb);
    return Vec3{aces_channel(safe.x), aces_channel(safe.y), aces_channel(safe.z)};
}

Vec3 apply_tonemap(Vec3 hdr_rgb, const TonemapParams& params) noexcept {
    const f32 exposure = (std::isfinite(params.exposure) && params.exposure > 0.0f) ? params.exposure : 0.0f;
    const Vec3 exposed = sanitize_hdr(sanitize_hdr(hdr_rgb) * exposure);

    if (params.hdr_output) {
        const f32 paper_white = (std::isfinite(params.paper_white_nits) && params.paper_white_nits > 0.0f)
                                    ? params.paper_white_nits
                                    : kDefaultPaperWhiteNits;
        const f32 raw_max = (std::isfinite(params.max_luminance_nits) && params.max_luminance_nits > 0.0f)
                                ? params.max_luminance_nits
                                : kDefaultMaxLuminanceNits;
        const f32 peak_scale = std::max(raw_max, paper_white) / paper_white;
        switch (params.op) {
        case TonemapOperator::AgX:
            return agx_inset_rolloff(exposed, peak_scale);
        case TonemapOperator::ACES:
            return aces_tonemap(exposed / peak_scale) * peak_scale;
        case TonemapOperator::None:
            return Vec3{std::clamp(exposed.x, 0.0f, peak_scale), std::clamp(exposed.y, 0.0f, peak_scale),
                        std::clamp(exposed.z, 0.0f, peak_scale)};
        }
        return Vec3{0.0f};
    }

    switch (params.op) {
    case TonemapOperator::AgX:
        return agx_tonemap(exposed);
    case TonemapOperator::ACES:
        return aces_tonemap(exposed);
    case TonemapOperator::None:
        return Vec3{std::clamp(exposed.x, 0.0f, 1.0f), std::clamp(exposed.y, 0.0f, 1.0f),
                    std::clamp(exposed.z, 0.0f, 1.0f)};
    }
    return Vec3{0.0f};
}

void build_hd2d_pipeline(FrameGraph& fg, const Hd2dSceneSubmission& scene) {
    const FGResourceHandle hdr_color = fg.create_texture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA16Float, "hdr_color"});
    const FGResourceHandle scene_depth = fg.create_texture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::D32Float, "scene_depth"});
    const FGResourceHandle ldr_capture = fg.create_texture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA8Unorm, "ldr_capture"});

    // Pass 1: 3D Terrain Mesh Pass
    fg.add_pass(FGPassDesc{
        "hd2d_terrain_3d",
        {{hdr_color, FGAccess::Write}, {scene_depth, FGAccess::Write}},
        false,
        [meshes = scene.terrain_meshes](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.cmd_begin_pass(cmd,
                               rhi::RenderPassDesc{"hd2d_terrain_3d", {}, {}, true, Vec4{0.02f, 0.03f, 0.05f, 1.0f}});
            for (const MeshInstance& m : meshes) {
                if (m.pipeline.valid()) dev.cmd_bind_pipeline(cmd, m.pipeline);
                dev.cmd_draw(cmd, m.vertex_count, 1);
            }
            dev.cmd_end_pass(cmd);
        },
    });

    // Pass 2: Depth-Sorted HD-2D Billboard Sprites
    auto sorted_sprites = scene.billboard_sprites;
    std::ranges::stable_sort(sorted_sprites, [](const SpriteInstance& a, const SpriteInstance& b) {
        return a.camera_depth > b.camera_depth;
    });

    fg.add_pass(FGPassDesc{
        "hd2d_billboard_sprites",
        {{hdr_color, FGAccess::ReadWrite}, {scene_depth, FGAccess::Read}},
        false,
        [sprites = std::move(sorted_sprites), pso = scene.sprite_pipeline](rhi::Device& dev,
                                                                           rhi::CommandListHandle cmd) {
            dev.cmd_begin_pass(cmd, rhi::RenderPassDesc{"hd2d_billboard_sprites", {}, {}, false, Vec4{0.0f}});
            if (pso.valid()) dev.cmd_bind_pipeline(cmd, pso);
            if (!sprites.empty()) {
                dev.cmd_draw(cmd, 6u, static_cast<u32>(sprites.size()));
            }
            dev.cmd_end_pass(cmd);
        },
    });

    // Pass 3: AgX HDR Tone-Mapping Post-Pass -> Offscreen Capture Target
    fg.add_pass(FGPassDesc{
        "agx_tonemap_capture",
        {{hdr_color, FGAccess::Read}, {ldr_capture, FGAccess::Write}},
        true, // side-effect: final offscreen capture target
        [pso = scene.agx_pipeline](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.cmd_begin_pass(cmd, rhi::RenderPassDesc{"agx_tonemap_capture", {}, {}, false, Vec4{0.0f}});
            if (pso.valid()) dev.cmd_bind_pipeline(cmd, pso);
            dev.cmd_draw(cmd, 3u, 1u); // full-screen triangle
            dev.cmd_end_pass(cmd);
        },
    });
}

} // namespace client
