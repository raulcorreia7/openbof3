#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <array>

namespace client {

// --- 5. Mod-Injectable Slang Post Passes ---

void ModPostPassRegistry::register_pass(ModPostPassDesc desc) {
    for (ModPostPassDesc& existing : passes) {
        if (existing.id == desc.id) {
            existing = std::move(desc);
            return;
        }
    }
    passes.push_back(std::move(desc));
}

bool ModPostPassRegistry::unregister_pass(StrID id) {
    return std::erase_if(passes, [id](const ModPostPassDesc& p) { return p.id == id; }) > 0u;
}

std::vector<const ModPostPassDesc*> ModPostPassRegistry::ordered_enabled_passes() const {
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

Expected<usize, Str> build_advanced_hd2d_pipeline(FrameGraph& fg, rhi::Device& device, const AdvancedHd2dScene& scene,
                                                  const ModPostPassRegistry& mod_passes,
                                                  slang::ShaderCache& shader_cache) {
    const FGResourceHandle light_grid =
        fg.create_texture(rhi::TextureDesc{16u, 9u, 1u, rhi::TextureFormat::RGBA16Float, "clustered_light_grid"});
    const FGResourceHandle gi_field =
        fg.create_texture(rhi::TextureDesc{64u, 64u, 1u, rhi::TextureFormat::RGBA16Float, "gi_irradiance_field"});
    const FGResourceHandle hdr_target =
        fg.create_texture(rhi::TextureDesc{1280u, 720u, 1u, rhi::TextureFormat::RGBA16Float, "hd2d_hdr"});

    // Pass 1: Clustered Forward+ Light Culling Compute
    fg.add_pass(FGPassDesc{
        "ClusteredLightCull",
        {{light_grid, FGAccess::Write}},
        false,
        [pso = scene.light_cull_pso, count = std::max<u32>(scene.light_count, 1u)](rhi::Device& dev,
                                                                                   rhi::CommandListHandle cmd) {
            dev.cmd_bind_pipeline(cmd, pso);
            dev.cmd_dispatch(cmd, (count + 63u) / 64u, 1u, 1u);
        },
    });

    // Pass 2: Tier 1 Compute Radiance Cascades GI OR live-toggled Tier 2 Hardware RTX RayQuery
    const bool use_rtx = (scene.gi_tier == GiTier::HardwareRtx) && device.supports_ray_queries();
    fg.add_pass(FGPassDesc{
        use_rtx ? "HardwareRtxRayQueryGI" : "RadianceCascadesGI",
        {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Write}},
        false,
        [use_rtx, rc_pso = scene.radiance_cascades_pso, rtx_pso = scene.rtx_rayquery_pso](rhi::Device& dev,
                                                                                          rhi::CommandListHandle cmd) {
            dev.cmd_bind_pipeline(cmd, use_rtx ? rtx_pso : rc_pso);
            dev.cmd_dispatch(cmd, use_rtx ? 16u : 8u, use_rtx ? 9u : 8u, 1u);
        },
    });

    // Pass 3: HD-2D Forward+ Terrain + Depth-Sorted Sprites + AgX HDR Tone-Mapping
    const auto enabled_mods = mod_passes.ordered_enabled_passes();
    fg.add_pass(FGPassDesc{
        "Hd2dForwardPlusAgx",
        {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Read}, {hdr_target, FGAccess::Write}},
        enabled_mods.empty(),
        [&fg, hdr_target, pso = scene.base_scene.agx_pipeline](rhi::Device& dev, rhi::CommandListHandle cmd) {
            const std::array<rhi::TextureHandle, 1> targets{fg.physical_texture(hdr_target)};
            dev.cmd_begin_pass(
                cmd, rhi::RenderPassDesc{"Hd2dForwardPlusAgx", targets, {}, true, Vec4{0.02f, 0.02f, 0.04f, 1.0f}});
            dev.cmd_bind_pipeline(cmd, pso);
            dev.cmd_draw(cmd, 3u, 1u);
            dev.cmd_end_pass(cmd);
        },
    });

    // Pass 4..N: Mod-Injectable Slang Post Passes in priority order
    FGResourceHandle prev_target = hdr_target;
    usize injected = 0u;
    for (usize i = 0u; i < enabled_mods.size(); ++i) {
        const ModPostPassDesc* mp = enabled_mods[i];
        const slang::ShaderCompileRequest req{mp->id, mp->source_path, mp->source_code, "ps_main",
                                              slang::ShaderTarget::NullIR};
        const auto compiled = shader_cache.compile_or_load(req);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        const rhi::PipelineHandle mod_pso =
            device.create_pipeline(rhi::PipelineDesc{mp->id, compiled->content_hash, mp->source_path});
        const FGResourceHandle out_target =
            fg.create_texture(rhi::TextureDesc{1280u, 720u, 1u, rhi::TextureFormat::RGBA8Unorm, mp->source_path});
        const bool is_final = (i + 1u == enabled_mods.size());
        fg.add_pass(FGPassDesc{
            "ModPostPass:" + mp->source_path,
            {{prev_target, FGAccess::Read}, {out_target, FGAccess::Write}},
            is_final,
            [&fg, out_target, mod_pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                const std::array<rhi::TextureHandle, 1> targets{fg.physical_texture(out_target)};
                dev.cmd_begin_pass(cmd, rhi::RenderPassDesc{"ModPostPass", targets, {}, false, Vec4{0.0f}});
                dev.cmd_bind_pipeline(cmd, mod_pso);
                dev.cmd_draw(cmd, 3u, 1u);
                dev.cmd_end_pass(cmd);
            },
        });
        prev_target = out_target;
        ++injected;
    }

    return injected;
}

} // namespace client
