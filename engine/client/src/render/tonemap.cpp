#include <engine/client/frame_graph.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

constexpr f32 kMaxFiniteHdrChannel = 65504.0f; // Max finite IEEE 754 binary16 value (RGBA16Float).
constexpr f32 kInvSrgbGamma = 1.0f / 2.2f;
constexpr f32 kAcesA = 2.51f;
constexpr f32 kAcesB = 0.03f;
constexpr f32 kAcesC = 2.43f;
constexpr f32 kAcesD = 0.59f;
constexpr f32 kAcesE = 0.14f;
constexpr Vec4 kTerrainClearColor{0.02f, 0.03f, 0.05f, 1.0f};
constexpr u32 kBillboardQuadVertices = 6u;
constexpr u32 kFullscreenTriangleVertices = 3u;

[[nodiscard]] f32 SanitizeHdrChannel(f32 v) noexcept {
    if (std::isnan(v) || v <= 0.0f) return 0.0f;
    if (!std::isfinite(v)) return kMaxFiniteHdrChannel;
    return v;
}

[[nodiscard]] Vec3 SanitizeHdr(Vec3 rgb) noexcept {
    return Vec3{SanitizeHdrChannel(rgb.x), SanitizeHdrChannel(rgb.y), SanitizeHdrChannel(rgb.z)};
}

[[nodiscard]] f32 AcesChannel(f32 x) noexcept {
    const f32 num = x * (kAcesA * x + kAcesB);
    const f32 den = x * (kAcesC * x + kAcesD) + kAcesE;
    return std::clamp(num / den, 0.0f, 1.0f);
}

[[nodiscard]] Vec3 AgxInsetRolloff(Vec3 safe_rgb, f32 peak_scale) noexcept {
    const f32 luma = 0.2126f * safe_rgb.x + 0.7152f * safe_rgb.y + 0.0722f * safe_rgb.z;
    const f32 desat = std::clamp(luma / (luma + 2.5f * peak_scale), 0.0f, 0.35f);
    const Vec3 inset = math::Lerp(safe_rgb, Vec3{luma}, desat);
    return Vec3{
        std::clamp((inset.x / (inset.x + peak_scale)) * peak_scale, 0.0f, peak_scale),
        std::clamp((inset.y / (inset.y + peak_scale)) * peak_scale, 0.0f, peak_scale),
        std::clamp((inset.z / (inset.z + peak_scale)) * peak_scale, 0.0f, peak_scale),
    };
}

} // namespace

Vec3 AgxTonemap(Vec3 hdr_rgb) noexcept {
    // AgX-inspired smooth highlight roll-off with gentle highlight desaturation in [0, 1].
    const Vec3 mapped = AgxInsetRolloff(SanitizeHdr(hdr_rgb), 1.0f);
    return Vec3{
        std::pow(mapped.x, kInvSrgbGamma),
        std::pow(mapped.y, kInvSrgbGamma),
        std::pow(mapped.z, kInvSrgbGamma),
    };
}

Vec3 AcesTonemap(Vec3 hdr_rgb) noexcept {
    const Vec3 safe = SanitizeHdr(hdr_rgb);
    return Vec3{AcesChannel(safe.x), AcesChannel(safe.y), AcesChannel(safe.z)};
}

Vec3 ApplyTonemap(Vec3 hdr_rgb, const TonemapParams& params) noexcept {
    const f32 exposure = (std::isfinite(params.exposure) && params.exposure > 0.0f) ? params.exposure : 0.0f;
    const Vec3 exposed = SanitizeHdr(SanitizeHdr(hdr_rgb) * exposure);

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
            return AgxInsetRolloff(exposed, peak_scale);
        case TonemapOperator::ACES:
            return AcesTonemap(exposed / peak_scale) * peak_scale;
        case TonemapOperator::None:
            return Vec3{std::clamp(exposed.x, 0.0f, peak_scale), std::clamp(exposed.y, 0.0f, peak_scale),
                        std::clamp(exposed.z, 0.0f, peak_scale)};
        }
        return Vec3{0.0f};
    }

    switch (params.op) {
    case TonemapOperator::AgX:
        return AgxTonemap(exposed);
    case TonemapOperator::ACES:
        return AcesTonemap(exposed);
    case TonemapOperator::None:
        return Vec3{std::clamp(exposed.x, 0.0f, 1.0f), std::clamp(exposed.y, 0.0f, 1.0f),
                    std::clamp(exposed.z, 0.0f, 1.0f)};
    }
    return Vec3{0.0f};
}

void BuildHd2dPipeline(FrameGraph& fg, const Hd2dSceneSubmission& scene) {
    const FGResourceHandle hdr_color = fg.CreateTexture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA16Float, "hdr_color"});
    const FGResourceHandle scene_depth = fg.CreateTexture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::D32Float, "scene_depth"});
    const FGResourceHandle ldr_capture = fg.CreateTexture(
        rhi::TextureDesc{scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA8Unorm, "ldr_capture"});

    // Pass 1: 3D Terrain Mesh Pass
    fg.AddPass(FGPassDesc{
        "hd2d_terrain_3d",
        {{hdr_color, FGAccess::Write}, {scene_depth, FGAccess::Write}},
        false,
        [meshes = scene.terrain_meshes](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"hd2d_terrain_3d", {}, {}, true, kTerrainClearColor});
            for (const MeshInstance& m : meshes) {
                if (m.pipeline.Valid()) dev.CmdBindPipeline(cmd, m.pipeline);
                dev.CmdDraw(cmd, m.vertex_count, 1);
            }
            dev.CmdEndPass(cmd);
        },
    });

    // Pass 2: Depth-Sorted HD-2D Billboard Sprites
    auto sorted_sprites = scene.billboard_sprites;
    std::ranges::stable_sort(sorted_sprites, [](const SpriteInstance& a, const SpriteInstance& b) {
        return a.camera_depth > b.camera_depth;
    });

    fg.AddPass(FGPassDesc{
        "hd2d_billboard_sprites",
        {{hdr_color, FGAccess::ReadWrite}, {scene_depth, FGAccess::Read}},
        false,
        [sprites = std::move(sorted_sprites), pso = scene.sprite_pipeline](rhi::Device& dev,
                                                                           rhi::CommandListHandle cmd) {
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"hd2d_billboard_sprites", {}, {}, false, Vec4{0.0f}});
            if (pso.Valid()) dev.CmdBindPipeline(cmd, pso);
            if (!sprites.empty()) {
                dev.CmdDraw(cmd, kBillboardQuadVertices, static_cast<u32>(sprites.size()));
            }
            dev.CmdEndPass(cmd);
        },
    });

    // Pass 3: AgX HDR Tone-Mapping Post-Pass -> Offscreen Capture Target
    fg.AddPass(FGPassDesc{
        "agx_tonemap_capture",
        {{hdr_color, FGAccess::Read}, {ldr_capture, FGAccess::Write}},
        true, // side-effect: final offscreen capture target
        [pso = scene.agx_pipeline](rhi::Device& dev, rhi::CommandListHandle cmd) {
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"agx_tonemap_capture", {}, {}, false, Vec4{0.0f}});
            if (pso.Valid()) dev.CmdBindPipeline(cmd, pso);
            dev.CmdDraw(cmd, kFullscreenTriangleVertices, 1u); // full-screen triangle
            dev.CmdEndPass(cmd);
        },
    });
}

} // namespace client
