#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace client {

namespace {

constexpr u32 kLightCullGroupSize = 64u;
constexpr u32 kLightGridWidth = 16u;
constexpr u32 kLightGridHeight = 9u;
constexpr u32 kGiFieldSize = 64u;
constexpr u32 kHd2dTargetWidth = 1280u;
constexpr u32 kHd2dTargetHeight = 720u;
constexpr u32 kRtxGiDispatchX = 16u;
constexpr u32 kRtxGiDispatchY = 9u;
constexpr u32 kRadianceGiDispatchXY = 8u;
constexpr u32 kFullscreenTriangleVertices = 3u;
constexpr Vec4 kForwardPlusClearColor{0.02f, 0.02f, 0.04f, 1.0f};

[[nodiscard]] Expected<usize, Str> AppendModPostPasses(FrameGraph& fg, rhi::Device& device,
                                                       FGResourceHandle input_target,
                                                       std::span<const ModPostPassDesc* const> enabled_mods,
                                                       rhi::ShaderCache& shader_cache) {
    FGResourceHandle prev_target = input_target;
    usize injected = 0u;
    for (usize i = 0u; i < enabled_mods.size(); ++i) {
        const ModPostPassDesc* mp = enabled_mods[i];
        const rhi::ShaderCompileRequest req{mp->id, mp->source_path, mp->source_code, "ps_main",
                                            rhi::ShaderTarget::NullIR};
        const auto compiled = shader_cache.CompileOrLoad(req);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        const rhi::PipelineHandle mod_pso =
            device.CreatePipeline(rhi::PipelineDesc{mp->id, compiled->content_hash, mp->source_path});
        const FGResourceHandle out_target = fg.CreateTexture(
            rhi::TextureDesc{kHd2dTargetWidth, kHd2dTargetHeight, 1u, rhi::TextureFormat::RGBA8Unorm, mp->source_path});
        const bool is_final = (i + 1u == enabled_mods.size());
        const Str pass_label = "ModPostPass:" + mp->source_path;
        fg.AddPass(pass_label, {{prev_target, FGAccess::Read}, {out_target, FGAccess::Write}}, is_final,
                   fg.AllocCallback([&fg, out_target, mod_pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                       const std::array<rhi::TextureHandle, 1> targets{fg.PhysicalTexture(out_target)};
                       dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"ModPostPass", targets, {}, false, Vec4{0.0f}});
                       dev.CmdBindPipeline(cmd, mod_pso);
                       dev.CmdDraw(cmd, kFullscreenTriangleVertices, 1u);
                       dev.CmdEndPass(cmd);
                   }));
        prev_target = out_target;
        ++injected;
    }
    return injected;
}

} // namespace

// --- 5. Mod-Injectable Slang Post Passes ---

void ModPostPassRegistry::RegisterPass(ModPostPassDesc desc) {
    for (ModPostPassDesc& existing : passes) {
        if (existing.id == desc.id) {
            existing = std::move(desc);
            return;
        }
    }
    passes.push_back(std::move(desc));
}

bool ModPostPassRegistry::UnregisterPass(StrID id) {
    return std::erase_if(passes, [id](const ModPostPassDesc& p) { return p.id == id; }) > 0u;
}

std::vector<const ModPostPassDesc*> ModPostPassRegistry::OrderedEnabledPasses() const {
    std::vector<const ModPostPassDesc*> out;
    for (const ModPostPassDesc& p : passes) {
        if (p.enabled) out.push_back(&p);
    }
    std::ranges::stable_sort(out, [](const ModPostPassDesc* a, const ModPostPassDesc* b) {
        if (a->priority != b->priority) return a->priority < b->priority;
        return a->id.hash < b->id.hash;
    });
    return out;
}

Expected<usize, Str> BuildAdvancedHd2dPipeline(FrameGraph& fg, rhi::Device& device, const AdvancedHd2dScene& scene,
                                               const ModPostPassRegistry& mod_passes, rhi::ShaderCache& shader_cache) {
    const FGResourceHandle light_grid = fg.CreateTexture(rhi::TextureDesc{
        kLightGridWidth, kLightGridHeight, 1u, rhi::TextureFormat::RGBA16Float, "clustered_light_grid"});
    const FGResourceHandle gi_field = fg.CreateTexture(
        rhi::TextureDesc{kGiFieldSize, kGiFieldSize, 1u, rhi::TextureFormat::RGBA16Float, "gi_irradiance_field"});
    const FGResourceHandle hdr_target = fg.CreateTexture(
        rhi::TextureDesc{kHd2dTargetWidth, kHd2dTargetHeight, 1u, rhi::TextureFormat::RGBA16Float, "hd2d_hdr"});

    // Pass 1: Clustered Forward+ Light Culling Compute
    fg.AddPass("ClusteredLightCull", {{light_grid, FGAccess::Write}}, false,
               fg.AllocCallback([pso = scene.light_cull_pso, count = std::max<u32>(scene.light_count, 1u)](
                                    rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBindPipeline(cmd, pso);
                   dev.CmdDispatch(cmd, (count + kLightCullGroupSize - 1u) / kLightCullGroupSize, 1u, 1u);
               }));

    // Pass 2: Tier 1 Compute Radiance Cascades GI OR live-toggled Tier 2 Hardware RTX RayQuery
    const bool use_rtx = (scene.gi_tier == GiTier::HardwareRtx) && device.SupportsRayQueries();
    fg.AddPass(use_rtx ? "HardwareRtxRayQueryGI" : "RadianceCascadesGI",
               {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Write}}, false,
               fg.AllocCallback([use_rtx, rc_pso = scene.radiance_cascades_pso,
                                 rtx_pso = scene.rtx_rayquery_pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                   dev.CmdBindPipeline(cmd, use_rtx ? rtx_pso : rc_pso);
                   dev.CmdDispatch(cmd, use_rtx ? kRtxGiDispatchX : kRadianceGiDispatchXY,
                                   use_rtx ? kRtxGiDispatchY : kRadianceGiDispatchXY, 1u);
               }));

    // Pass 3: HD-2D Forward+ Terrain + Depth-Sorted Sprites + AgX HDR Tone-Mapping
    const auto enabled_mods = mod_passes.OrderedEnabledPasses();
    fg.AddPass(
        "Hd2dForwardPlusAgx", {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Read}, {hdr_target, FGAccess::Write}},
        enabled_mods.empty(),
        fg.AllocCallback([&fg, hdr_target, pso = scene.base_scene.agx_pipeline](rhi::Device& dev,
                                                                                rhi::CommandListHandle cmd) {
            const std::array<rhi::TextureHandle, 1> targets{fg.PhysicalTexture(hdr_target)};
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"Hd2dForwardPlusAgx", targets, {}, true, kForwardPlusClearColor});
            dev.CmdBindPipeline(cmd, pso);
            dev.CmdDraw(cmd, kFullscreenTriangleVertices, 1u);
            dev.CmdEndPass(cmd);
        }));

    // Pass 4..N: Mod-Injectable Slang Post Passes in priority order
    return AppendModPostPasses(fg, device, hdr_target, enabled_mods, shader_cache);
}

} // namespace client
