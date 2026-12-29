#include <engine/client/render/frame_graph.hpp>

#include <algorithm>
#include <array>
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
constexpr f32 kPbrNeutralStartCompression = 0.8f - 0.04f;
constexpr f32 kPbrNeutralDesaturation = 0.15f;
constexpr f32 kPbrNeutralToeThreshold = 0.08f;
constexpr f32 kPbrNeutralToeQuad = 6.25f;
constexpr f32 kPbrNeutralToeOffset = 0.04f;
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

Vec3 KhronosPbrNeutralTonemap(Vec3 hdr_rgb) noexcept {
    Vec3 color = SanitizeHdr(hdr_rgb);
    const f32 min_c = std::min({color.x, color.y, color.z});
    const f32 offset =
        min_c < kPbrNeutralToeThreshold ? (min_c - kPbrNeutralToeQuad * min_c * min_c) : kPbrNeutralToeOffset;
    color = Vec3{std::max(0.0f, color.x - offset), std::max(0.0f, color.y - offset), std::max(0.0f, color.z - offset)};

    const f32 peak = std::max({color.x, color.y, color.z});
    if (peak < kPbrNeutralStartCompression) {
        return Vec3{std::clamp(color.x, 0.0f, 1.0f), std::clamp(color.y, 0.0f, 1.0f), std::clamp(color.z, 0.0f, 1.0f)};
    }

    const f32 d = 1.0f - kPbrNeutralStartCompression;
    const f32 new_peak = 1.0f - (d * d) / (peak + d - kPbrNeutralStartCompression);
    color = color * (new_peak / peak);

    const f32 g = 1.0f - 1.0f / (kPbrNeutralDesaturation * (peak - new_peak) + 1.0f);
    const Vec3 mapped = math::Lerp(color, Vec3{new_peak}, g);
    return Vec3{std::clamp(mapped.x, 0.0f, 1.0f), std::clamp(mapped.y, 0.0f, 1.0f), std::clamp(mapped.z, 0.0f, 1.0f)};
}

Vec3 AgxTonemap(Vec3 hdr_rgb) noexcept {
    // AgX-inspired smooth highlight roll-off with gentle highlight desaturation in [0, 1].
    const Vec3 mapped = AgxInsetRolloff(SanitizeHdr(hdr_rgb), 1.0f);
    return Vec3{
        std::pow(mapped.x, kInvSrgbGamma),
        std::pow(mapped.y, kInvSrgbGamma),
        std::pow(mapped.z, kInvSrgbGamma),
    };
}

Vec3 Aces20Tonemap(Vec3 hdr_rgb) noexcept {
    const Vec3 safe = SanitizeHdr(hdr_rgb);
    return Vec3{AcesChannel(safe.x), AcesChannel(safe.y), AcesChannel(safe.z)};
}

namespace {

[[nodiscard]] Vec3 ApplyTonemapHdr(Vec3 exposed, const TonemapParams& params) noexcept {
    const f32 paper_white = (std::isfinite(params.paper_white_nits) && params.paper_white_nits > 0.0f)
                                ? params.paper_white_nits
                                : kDefaultPaperWhiteNits;
    const f32 raw_max = (std::isfinite(params.max_luminance_nits) && params.max_luminance_nits > 0.0f)
                            ? params.max_luminance_nits
                            : kDefaultMaxLuminanceNits;
    const f32 peak_scale = std::max(raw_max, paper_white) / paper_white;
    switch (params.op) {
    case TonemapOperator::Bypass:
        return Vec3{std::clamp(exposed.x, 0.0f, peak_scale), std::clamp(exposed.y, 0.0f, peak_scale),
                    std::clamp(exposed.z, 0.0f, peak_scale)};
    case TonemapOperator::KhronosPbrNeutral:
        return KhronosPbrNeutralTonemap(exposed / peak_scale) * peak_scale;
    case TonemapOperator::AgX:
        return AgxInsetRolloff(exposed, peak_scale);
    case TonemapOperator::Aces20:
        return Aces20Tonemap(exposed / peak_scale) * peak_scale;
    }
    return Vec3{0.0f};
}

[[nodiscard]] Vec3 ApplyTonemapSdr(Vec3 exposed, TonemapOperator op) noexcept {
    switch (op) {
    case TonemapOperator::Bypass:
        return Vec3{std::clamp(exposed.x, 0.0f, 1.0f), std::clamp(exposed.y, 0.0f, 1.0f),
                    std::clamp(exposed.z, 0.0f, 1.0f)};
    case TonemapOperator::KhronosPbrNeutral:
        return KhronosPbrNeutralTonemap(exposed);
    case TonemapOperator::AgX:
        return AgxTonemap(exposed);
    case TonemapOperator::Aces20:
        return Aces20Tonemap(exposed);
    }
    return Vec3{0.0f};
}

} // namespace

Vec3 ApplyTonemap(Vec3 hdr_rgb, const TonemapParams& params) noexcept {
    const f32 exposure = (std::isfinite(params.exposure) && params.exposure > 0.0f) ? params.exposure : 0.0f;
    const Vec3 exposed = SanitizeHdr(SanitizeHdr(hdr_rgb) * exposure);
    return params.hdr_output ? ApplyTonemapHdr(exposed, params) : ApplyTonemapSdr(exposed, params.op);
}

SwapchainHdrNegotiation NegotiateSwapchainHdr(rhi::Device& device, void* native_window, bool prefer_hdr,
                                              rhi::PresentMode present) {
    SwapchainHdrNegotiation out{};
    const rhi::WindowHandle window{native_window};
    if (!window) return out;
    const bool wants_hdr =
        prefer_hdr && device.SupportsSwapchainComposition(window, rhi::SwapchainComposition::HDRExtendedLinear);
    const rhi::SwapchainComposition desired =
        wants_hdr ? rhi::SwapchainComposition::HDRExtendedLinear : rhi::SwapchainComposition::SDR;
    if (device.ConfigureSwapchain(window, desired, present)) {
        out.composition = device.GetSwapchainComposition(window);
        out.format = device.SwapchainFormat(window);
        out.hdr_extended_linear = (out.composition == rhi::SwapchainComposition::HDRExtendedLinear);
    }
    return out;
}

namespace {

void AddFullscreenPostPass(FrameGraph& fg, StrView pass_name, FGResourceHandle src, FGResourceHandle dst,
                           bool side_effect, rhi::PipelineHandle pso) {
    fg.AddPass(pass_name, {{src, FGAccess::Read}, {dst, FGAccess::Write}}, side_effect,
               fg.AllocCallback([pass_name, pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBeginPass(cmd, rhi::RenderPassDesc{pass_name, {}, {}, false, Vec4{0.0f}});
                   if (pso.Valid()) dev.CmdBindPipeline(cmd, pso);
                   dev.CmdDraw(cmd, kFullscreenTriangleVertices, 1u);
                   dev.CmdEndPass(cmd);
               }));
}

} // namespace

void BuildHd2dPipeline(FrameGraph& fg, const Hd2dSceneSubmission& scene) {
    const FGResourceHandle hdr_color = fg.CreateTexture(rhi::TextureDesc{
        scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA16Float, "hdr_color", true, true});
    const FGResourceHandle scene_depth = fg.CreateTexture(rhi::TextureDesc{
        scene.target_width, scene.target_height, 1, rhi::TextureFormat::D32Float, "scene_depth", false, false});
    const FGResourceHandle post_intermediate = fg.CreateTexture(rhi::TextureDesc{
        scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA8Unorm, "ldr_capture", true, true});

    core::VirtualArena& arena = fg.ActiveArena();

    // Stage 1: 3D Terrain Mesh Pass (arena-backed mesh span, zero heap allocations).
    const Span<const MeshInstance> terrain_span =
        !scene.terrain_meshes.empty()
            ? arena.Clone(Span<const MeshInstance>{scene.terrain_meshes.data(), scene.terrain_meshes.size()})
            : Span<const MeshInstance>{};
    fg.AddPass("hd2d_terrain_3d", {{hdr_color, FGAccess::Write}, {scene_depth, FGAccess::Write}}, false,
               fg.AllocCallback([terrain_span](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"hd2d_terrain_3d", {}, {}, true, kTerrainClearColor});
                   for (const MeshInstance& m : terrain_span) {
                       if (m.pipeline.Valid()) dev.CmdBindPipeline(cmd, m.pipeline);
                       dev.CmdDraw(cmd, m.vertex_count, 1);
                   }
                   dev.CmdEndPass(cmd);
               }));

    // Stage 2: Depth-Sorted HD-2D Billboard Sprites (sorted in arena memory, zero heap allocations).
    const u32 sprite_count = static_cast<u32>(scene.billboard_sprites.size());
    if (sprite_count > 1u) {
        MutSpan<SpriteInstance> sorted_sprites =
            arena.Clone(Span<const SpriteInstance>{scene.billboard_sprites.data(), scene.billboard_sprites.size()});
        std::ranges::sort(sorted_sprites, [](const SpriteInstance& a, const SpriteInstance& b) noexcept {
            return a.camera_depth > b.camera_depth;
        });
    }
    const rhi::PipelineHandle sprite_pso = scene.sprite_pipeline;
    fg.AddPass("hd2d_billboard_sprites", {{hdr_color, FGAccess::ReadWrite}, {scene_depth, FGAccess::Read}}, false,
               fg.AllocCallback([sprite_count, sprite_pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"hd2d_billboard_sprites", {}, {}, false, Vec4{0.0f}});
                   if (sprite_pso.Valid()) dev.CmdBindPipeline(cmd, sprite_pso);
                   if (sprite_count > 0u) dev.CmdDraw(cmd, kBillboardQuadVertices, sprite_count);
                   dev.CmdEndPass(cmd);
               }));

    // Stage 3: HDR Tone-Mapping -> Sampleable Intermediate before optional Mod Post & Write-Only Swapchain.
    const bool has_mod_post = scene.mod_post_pipeline.Valid();
    const bool has_swapchain = scene.swapchain_target.Valid();
    AddFullscreenPostPass(fg, "agx_tonemap_capture", hdr_color, post_intermediate, !has_mod_post && !has_swapchain,
                          scene.agx_pipeline);

    FGResourceHandle final_sampleable = post_intermediate;
    if (has_mod_post) {
        const FGResourceHandle mod_post_out = fg.CreateTexture(rhi::TextureDesc{
            scene.target_width, scene.target_height, 1, rhi::TextureFormat::RGBA8Unorm, "mod_post_output", true, true});
        AddFullscreenPostPass(fg, "mod_post_pass", post_intermediate, mod_post_out, !has_swapchain,
                              scene.mod_post_pipeline);
        final_sampleable = mod_post_out;
    }
    if (has_swapchain) {
        const rhi::TextureDesc swap_desc{
            scene.target_width, scene.target_height, 1u, scene.swapchain_format, "swapchain", true, false};
        const FGResourceHandle swap_res =
            fg.ImportTexture(scene.swapchain_target, swap_desc, rhi::ResourceState::RenderTarget);
        AddFullscreenPostPass(fg, "present_swapchain", final_sampleable, swap_res, true, scene.present_pipeline);
    }
}

} // namespace client
