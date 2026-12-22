#include <engine/client/frame_graph.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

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
    const Vec3 inset = math::lerp(safe_rgb, Vec3{luma}, desat);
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
