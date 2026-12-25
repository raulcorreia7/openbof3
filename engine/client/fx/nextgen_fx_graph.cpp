#include <engine/client/nextgen_fx_graph.hpp>
#include <engine/client/shader_library.hpp>
#ifdef ENGINE_HAS_SLANG
  #include <engine/rhi/shader_compiler.hpp>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace client {

namespace {

constexpr u32 kFullscreenTriVerts = 3u;
constexpr u32 kParticleQuadVerts = 6u;
constexpr u32 kHalfDivisor = 2u;
constexpr f32 kParticleWorldScale = 0.12f;
constexpr f32 kParticleMinHalfSize = 0.006f;
constexpr f32 kParticleMaxHalfSize = 0.14f;
constexpr f32 kParticleEmissiveBoost = 2.0f;
constexpr f32 kParticleSizeToNdc = 0.025f;
constexpr f32 kParticleNdcClamp = 0.95f;
constexpr f32 kTonemapCodeBypass = 0.0f;
constexpr f32 kTonemapCodeNeutral = 1.0f;
constexpr f32 kTonemapCodeAgx = 2.0f;
constexpr f32 kTonemapCodeAces20 = 3.0f;
constexpr usize kRgba8Channels = 4u;
constexpr usize kMaxCascadePassAccesses = 4u;
constexpr usize kMaxCompositePassAccesses = 3u;
constexpr u32 kRadianceSamplerCount = 3u;
constexpr u32 kParticleAttrCount = 3u;
constexpr u64 kNullHashRadiance = 0x101u;
constexpr u64 kNullHashParticles = 0x102u;
constexpr u64 kNullHashParticleSim = 0x103u;
constexpr u64 kNullHashTonemap = 0x104u;
constexpr byte kChannelZero = byte{0};
constexpr byte kChannelMax = byte{255};

constexpr std::array<StrView, kRadianceCascadeLevels> kFxCascadeTexNames{"fx_rc_0", "fx_rc_1", "fx_rc_2", "fx_rc_3",
                                                                         "fx_rc_4"};
constexpr std::array<StrView, kRadianceCascadeLevels> kFxCascadePassNames{
    "fx_rc_pass_0", "fx_rc_pass_1", "fx_rc_pass_2", "fx_rc_pass_3", "fx_rc_pass_4"};

struct RadianceCascadeUniforms {
    Vec4 cascade_info{0.0f}; // x: level, y: total_levels, z: ray_length_uv, w: ray_steps
    Vec4 merge_params{0.0f}; // x: coarse_weight, y: emissive_gain, z: inv_width, w: inv_height
};

struct FxCompositeUniforms {
    Vec4 tonemap{1.0f};
    Vec4 bloom_vignette{0.0f};
    Vec4 fade_flash{0.0f};
};

[[nodiscard]] u32 HalfExtent(u32 v) noexcept {
    return std::max(1u, (v + 1u) / kHalfDivisor);
}

[[nodiscard]] f32 TonemapOperatorCode(TonemapOperator op) noexcept {
    switch (op) {
    case TonemapOperator::Bypass:
        return kTonemapCodeBypass;
    case TonemapOperator::KhronosPbrNeutral:
        return kTonemapCodeNeutral;
    case TonemapOperator::AgX:
        return kTonemapCodeAgx;
    case TonemapOperator::Aces20:
        return kTonemapCodeAces20;
    }
    return kTonemapCodeBypass;
}

#ifdef ENGINE_HAS_SLANG
[[nodiscard]] bool CompileSpirv(rhi::ShaderCache& cache, StrID id, StrView path, StrView src, rhi::ShaderStage stage,
                                std::vector<byte>& out) {
    if (src.empty()) return false;
    const rhi::ShaderCompileRequest req{id, Str{path}, Str{src}, "main", rhi::ShaderTarget::SpirV, stage};
    const auto compiled = cache.CompileOrLoad(req);
    if (!compiled) return false;
    out = compiled->ir_blob;
    return !out.empty();
}
#endif

[[nodiscard]] bool CreateSolid1x1Texture(rhi::Device& device, rhi::TextureHandle& out,
                                         std::array<byte, kRgba8Channels> rgba, cstr name) {
    out = device.CreateTexture(rhi::TextureDesc{1u, 1u, 1u, rhi::TextureFormat::RGBA8Unorm, name, false, true});
    if (!device.Valid(out)) return false;
    return device.UploadTextureRgba8(out, ByteSpan{rgba});
}

#ifdef ENGINE_HAS_SLANG
struct FxCompiledShaders {
    std::vector<byte> fs_vert;
    std::vector<byte> rc_frag;
    std::vector<byte> comp_frag;
    std::vector<byte> scene_vert;
    std::vector<byte> scene_frag;
};

[[nodiscard]] bool CompileFxShaders(rhi::ShaderCache& cache, FxCompiledShaders& out) {
    const Str scene_frag_src = Str{FindEmbeddedShader("common/scene_header.glsl").value_or(StrView{})} +
                               Str{FindEmbeddedShader("scene/scene.frag").value_or(StrView{})};
    return CompileSpirv(cache, "fx_fs.vs"_id, "fullscreen.vert",
                        FindEmbeddedShader("post/fullscreen.vert").value_or(StrView{}), rhi::ShaderStage::Vertex,
                        out.fs_vert) &&
           CompileSpirv(cache, "fx_rc.fs"_id, "radiance_cascades.frag",
                        FindEmbeddedShader("post/radiance_cascades.frag").value_or(StrView{}),
                        rhi::ShaderStage::Fragment, out.rc_frag) &&
           CompileSpirv(cache, "fx_comp.fs"_id, "hd2d_composite.frag",
                        FindEmbeddedShader("post/hd2d_composite.frag").value_or(StrView{}), rhi::ShaderStage::Fragment,
                        out.comp_frag) &&
           CompileSpirv(cache, "fx_part.vs"_id, "scene.vert",
                        FindEmbeddedShader("scene/scene.vert").value_or(StrView{}), rhi::ShaderStage::Vertex,
                        out.scene_vert) &&
           CompileSpirv(cache, "fx_part.fs"_id, "scene.frag", scene_frag_src, rhi::ShaderStage::Fragment,
                        out.scene_frag);
}

[[nodiscard]] bool CreateSlangFxPipelines(rhi::Device& device, rhi::TextureFormat output_format,
                                          rhi::ShaderCache* external_cache, rhi::PipelineHandle& radiance_pso,
                                          rhi::PipelineHandle& tonemap_pso, rhi::PipelineHandle& particle_pso) {
    rhi::ShaderCache local_cache;
    rhi::ShaderCache& cache = external_cache != nullptr ? *external_cache : local_cache;
    FxCompiledShaders shaders{};
    if (!CompileFxShaders(cache, shaders)) return false;

    rhi::GraphicsPipelineDesc rc_desc{};
    rc_desc.vertex_spirv = shaders.fs_vert;
    rc_desc.fragment_spirv = shaders.rc_frag;
    rc_desc.color_format = rhi::TextureFormat::RGBA16Float;
    rc_desc.num_fragment_samplers = kRadianceSamplerCount;
    rc_desc.num_fragment_uniform_buffers = 1u;
    rc_desc.debug_name = "fx_rc_gi";
    radiance_pso = device.CreateGraphicsPipeline(rc_desc);

    rhi::GraphicsPipelineDesc comp_desc{};
    comp_desc.vertex_spirv = shaders.fs_vert;
    comp_desc.fragment_spirv = shaders.comp_frag;
    comp_desc.color_format = output_format;
    comp_desc.num_fragment_samplers = 2u;
    comp_desc.num_fragment_uniform_buffers = 1u;
    comp_desc.debug_name = "fx_tonemap";
    tonemap_pso = device.CreateGraphicsPipeline(comp_desc);

    const std::array<rhi::VertexAttributeDesc, kParticleAttrCount> part_attrs{{
        {0u, 0u, rhi::VertexFormat::Float3, offsetof(FxParticleVertex, position)},
        {1u, 0u, rhi::VertexFormat::Float2, offsetof(FxParticleVertex, texel)},
        {2u, 0u, rhi::VertexFormat::Float4, offsetof(FxParticleVertex, color)},
    }};
    rhi::GraphicsPipelineDesc part_desc{};
    part_desc.vertex_spirv = shaders.scene_vert;
    part_desc.fragment_spirv = shaders.scene_frag;
    part_desc.vertex_stride = sizeof(FxParticleVertex);
    part_desc.vertex_attributes = part_attrs;
    part_desc.color_format = rhi::TextureFormat::RGBA16Float;
    part_desc.enable_blend = true;
    part_desc.blend_state = rhi::BlendState::Additive;
    part_desc.num_fragment_samplers = 1u;
    part_desc.debug_name = "fx_particles";
    particle_pso = device.CreateGraphicsPipeline(part_desc);

    return device.Valid(radiance_pso) && device.Valid(tonemap_pso) && device.Valid(particle_pso);
}
#endif

[[nodiscard]] FGResourceHandle ImportOrCreateFxTexture(FrameGraph& fg, rhi::TextureHandle ext, u32 w, u32 h,
                                                       rhi::TextureFormat fmt, cstr name) noexcept {
    const rhi::TextureDesc desc{w, h, 1u, fmt, name, true, true};
    return ext.Valid() ? fg.ImportTexture(ext, desc) : fg.CreateTexture(desc);
}

struct FxCascadeResources {
    rhi::PipelineHandle radiance_pso{};
    rhi::SamplerHandle linear{};
    rhi::SamplerHandle nearest{};
    rhi::TextureHandle black_tex{};
};

void AddRadianceCascadePasses(FrameGraph& fg, u32 width, u32 height, FGResourceHandle scene_emissive,
                              FGResourceHandle scene_depth, const NextGenFxFrameParams& params,
                              const FxCascadeResources& res, NextGenFxBuildResult& result) noexcept {
    const u32 levels = std::min(params.radiance_cascades, kRadianceCascadeLevels);
    if (levels == 0u) return;

    const u32 half_w = HalfExtent(width);
    const u32 half_h = HalfExtent(height);
    FGResourceHandle prev_cascade{};
    for (u32 i = 0u; i < levels; ++i) {
        const u32 level_idx = levels - 1u - i;
        const FGResourceHandle out = fg.CreateTexture(
            rhi::TextureDesc{half_w, half_h, 1u, rhi::TextureFormat::RGBA16Float, Str{kFxCascadeTexNames[level_idx]}});
        std::array<FGResourceAccess, kMaxCascadePassAccesses> acc{};
        usize acc_count = 0u;
        acc[acc_count++] = FGResourceAccess{scene_emissive, FGAccess::Read};
        acc[acc_count++] = FGResourceAccess{scene_depth, FGAccess::Read};
        if (prev_cascade.Valid()) acc[acc_count++] = FGResourceAccess{prev_cascade, FGAccess::Read};
        acc[acc_count++] = FGResourceAccess{out, FGAccess::Write};

        const RadianceCascadeUniforms rc_u{
            Vec4{static_cast<f32>(level_idx), static_cast<f32>(levels), kDefaultFxRayLengthUv,
                 static_cast<f32>(kDefaultFxRaySteps)},
            Vec4{kDefaultFxCoarseWeight, params.gi_emissive_gain, 1.0f / static_cast<f32>(half_w),
                 1.0f / static_cast<f32>(half_h)},
        };

        fg.AddPass(FGPassDesc{
            kFxCascadePassNames[level_idx],
            Span<const FGResourceAccess>{acc.data(), acc_count},
            false,
            fg.AllocCallback([&fg, out, scene_emissive, scene_depth, prev_cascade, rc_u, res,
                              label = kFxCascadePassNames[level_idx]](rhi::Device& dev, rhi::CommandListHandle cmd) {
                const std::array targets{fg.PhysicalTexture(out)};
                dev.CmdBeginPass(cmd, rhi::RenderPassDesc{label, targets, {}, false, Vec4{0.0f}});
                dev.CmdBindPipeline(cmd, res.radiance_pso);
                const rhi::TextureHandle em_tex = fg.PhysicalTexture(scene_emissive);
                const rhi::TextureHandle dp_tex = fg.PhysicalTexture(scene_depth);
                const rhi::TextureHandle coarse_tex =
                    prev_cascade.Valid() ? fg.PhysicalTexture(prev_cascade) : res.black_tex;
                (void)dev.CmdBindFragmentSampler(cmd, em_tex.Valid() ? em_tex : res.black_tex, res.linear, 0u);
                (void)dev.CmdBindFragmentSampler(cmd, dp_tex.Valid() ? dp_tex : res.black_tex, res.nearest, 1u);
                (void)dev.CmdBindFragmentSampler(cmd, coarse_tex.Valid() ? coarse_tex : res.black_tex, res.linear, 2u);
                (void)dev.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&rc_u, 1u}));
                dev.CmdDraw(cmd, kFullscreenTriVerts, 1u);
                dev.CmdEndPass(cmd);
            }),
        });
        prev_cascade = out;
    }
    result.gi_radiance = prev_cascade;
    result.active_cascades = levels;
}

void AddCompositePass(FrameGraph& fg, FGResourceHandle hdr_scene, FGResourceHandle gi_radiance,
                      FGResourceHandle ldr_output, const NextGenFxFrameParams& params, rhi::PipelineHandle tonemap_pso,
                      rhi::SamplerHandle linear, rhi::TextureHandle black_tex) noexcept {
    const f32 gi_gain = gi_radiance.Valid() ? params.gi_strength : 0.0f;
    const FxCompositeUniforms comp_u{
        Vec4{params.exposure, params.contrast, params.saturation, TonemapOperatorCode(params.tonemap)},
        Vec4{gi_gain, params.vignette_intensity, kDefaultVignetteRoundness, kDefaultVignetteSmoothness},
        Vec4{0.0f, 0.0f, 0.0f, 0.0f},
    };
    std::array<FGResourceAccess, kMaxCompositePassAccesses> comp_acc{};
    usize comp_count = 0u;
    comp_acc[comp_count++] = FGResourceAccess{hdr_scene, FGAccess::Read};
    if (gi_radiance.Valid()) comp_acc[comp_count++] = FGResourceAccess{gi_radiance, FGAccess::Read};
    comp_acc[comp_count++] = FGResourceAccess{ldr_output, FGAccess::Write};

    fg.AddPass(FGPassDesc{
        "fx_hdr_tonemap",
        Span<const FGResourceAccess>{comp_acc.data(), comp_count},
        true,
        fg.AllocCallback([&fg, hdr_scene, gi = gi_radiance, ldr_output, comp_u, tonemap_pso, linear,
                          black_tex](rhi::Device& dev, rhi::CommandListHandle cmd) {
            const std::array targets{fg.PhysicalTexture(ldr_output)};
            dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"fx_hdr_tonemap", targets, {}, false, Vec4{0.0f}});
            dev.CmdBindPipeline(cmd, tonemap_pso);
            const rhi::TextureHandle hdr_tex = fg.PhysicalTexture(hdr_scene);
            const rhi::TextureHandle gi_tex = gi.Valid() ? fg.PhysicalTexture(gi) : black_tex;
            (void)dev.CmdBindFragmentSampler(cmd, hdr_tex.Valid() ? hdr_tex : black_tex, linear, 0u);
            (void)dev.CmdBindFragmentSampler(cmd, gi_tex.Valid() ? gi_tex : black_tex, linear, 1u);
            (void)dev.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&comp_u, 1u}));
            dev.CmdDraw(cmd, kFullscreenTriVerts, 1u);
            dev.CmdEndPass(cmd);
        }),
    });
}

} // namespace

bool NextGenFxGraph::Initialize(rhi::Device& device, rhi::TextureFormat output_format, usize max_particles,
                                rhi::ShaderCache* external_cache) {
    if (m_ready) return true;
    if (!device.IsReady()) return false;

    m_output_format = output_format;
    m_max_particles = std::max<usize>(1u, max_particles);

    m_linear = device.CreateSampler(rhi::SamplerDesc{true, false, false, 1.0f});
    m_nearest = device.CreateSampler(rhi::SamplerDesc{false, false, false, 1.0f});
    const std::array<byte, kRgba8Channels> black_px{kChannelZero, kChannelZero, kChannelZero, kChannelMax};
    const std::array<byte, kRgba8Channels> white_px{kChannelMax, kChannelMax, kChannelMax, kChannelMax};
    const usize vb_bytes = m_max_particles * kParticleQuadVerts * sizeof(FxParticleVertex);
    m_particle_vb = device.CreateBuffer(
        rhi::BufferDesc{vb_bytes, static_cast<u32>(sizeof(FxParticleVertex)), "fx_part_vb", rhi::BufferUsage::Vertex});

    const bool base_ok = device.Valid(m_linear) && device.Valid(m_nearest) &&
                         CreateSolid1x1Texture(device, m_black_tex, black_px, "fx_black") &&
                         CreateSolid1x1Texture(device, m_white_tex, white_px, "fx_white") &&
                         device.Valid(m_particle_vb);
    if (!base_ok) {
        Shutdown(device);
        return false;
    }
    m_particle_verts.reserve(m_max_particles * kParticleQuadVerts);

    if (rhi::Device::Backend() == rhi::RHIBackendKind::Null) {
        m_radiance_pso = device.CreatePipeline(rhi::PipelineDesc{"fx_rc_gi"_id, kNullHashRadiance, "fx_rc_gi"});
        m_particle_pso =
            device.CreatePipeline(rhi::PipelineDesc{"fx_particles"_id, kNullHashParticles, "fx_particles"});
        m_particle_compute_pso =
            device.CreatePipeline(rhi::PipelineDesc{"fx_part_sim"_id, kNullHashParticleSim, "fx_part_sim"});
        m_tonemap_pso = device.CreatePipeline(rhi::PipelineDesc{"fx_tonemap"_id, kNullHashTonemap, "fx_tonemap"});
        m_ready = device.Valid(m_radiance_pso) && device.Valid(m_particle_pso) &&
                  device.Valid(m_particle_compute_pso) && device.Valid(m_tonemap_pso);
        if (!m_ready) Shutdown(device);
        return m_ready;
    }

#ifdef ENGINE_HAS_SLANG
    m_ready =
        CreateSlangFxPipelines(device, m_output_format, external_cache, m_radiance_pso, m_tonemap_pso, m_particle_pso);
    if (!m_ready) Shutdown(device);
    return m_ready;
#else
    (void)external_cache;
    Shutdown(device);
    return false;
#endif
}

void NextGenFxGraph::Shutdown(rhi::Device& device) noexcept {
    auto destroy_pso = [&](rhi::PipelineHandle& h) {
        if (h.Valid()) {
            device.DestroyPipeline(h);
            h = {};
        }
    };
    auto destroy_tex = [&](rhi::TextureHandle& h) {
        if (h.Valid()) {
            device.DestroyTexture(h);
            h = {};
        }
    };
    auto destroy_sampler = [&](rhi::SamplerHandle& h) {
        if (h.Valid()) {
            device.DestroySampler(h);
            h = {};
        }
    };
    destroy_pso(m_radiance_pso);
    destroy_pso(m_particle_pso);
    destroy_pso(m_particle_compute_pso);
    destroy_pso(m_tonemap_pso);
    destroy_sampler(m_linear);
    destroy_sampler(m_nearest);
    destroy_tex(m_black_tex);
    destroy_tex(m_white_tex);
    if (m_particle_vb.Valid()) {
        device.DestroyBuffer(m_particle_vb);
        m_particle_vb = {};
    }
    m_particle_verts.clear();
    m_ready = false;
}

u32 NextGenFxGraph::StageParticles(rhi::Device& device, const GpuParticleSystem& particles) noexcept {
    m_particle_verts.clear();
    const Span<const GpuParticle> live = particles.ReadBuffer();
    const usize count = std::min(live.size(), m_max_particles);
    if (count == 0u) return 0u;

    for (usize i = 0u; i < count; ++i) {
        const GpuParticle& p = live[i];
        const f32 cx = std::clamp(p.pos_age.x * kParticleWorldScale, -kParticleNdcClamp, kParticleNdcClamp);
        const f32 cy = std::clamp(p.pos_age.y * kParticleWorldScale, -kParticleNdcClamp, kParticleNdcClamp);
        const f32 half =
            std::clamp(p.size_emissive_frame_flags.x * kParticleSizeToNdc, kParticleMinHalfSize, kParticleMaxHalfSize);
        const f32 emissive = 1.0f + std::max(0.0f, p.size_emissive_frame_flags.y) * kParticleEmissiveBoost;
        const Vec4 col{p.color.x * emissive, p.color.y * emissive, p.color.z * emissive,
                       std::clamp(p.color.w, 0.0f, 1.0f)};

        const FxParticleVertex v0{{cx - half, cy - half, 0.0f}, {0.0f, 0.0f}, col};
        const FxParticleVertex v1{{cx + half, cy - half, 0.0f}, {1.0f, 0.0f}, col};
        const FxParticleVertex v2{{cx + half, cy + half, 0.0f}, {1.0f, 1.0f}, col};
        const FxParticleVertex v3{{cx - half, cy + half, 0.0f}, {0.0f, 1.0f}, col};
        m_particle_verts.push_back(v0);
        m_particle_verts.push_back(v1);
        m_particle_verts.push_back(v2);
        m_particle_verts.push_back(v0);
        m_particle_verts.push_back(v2);
        m_particle_verts.push_back(v3);
    }

    const auto bytes = std::as_bytes(std::span{m_particle_verts});
    if (!device.UploadBuffer(m_particle_vb, bytes)) {
        m_particle_verts.clear();
        return 0u;
    }
    return static_cast<u32>(count);
}

NextGenFxBuildResult NextGenFxGraph::Build(FrameGraph& fg, rhi::Device& device,
                                           const NextGenFxFrameParams& params) noexcept {
    NextGenFxBuildResult result{};
    if (!m_ready || params.width == 0u || params.height == 0u) return result;

    const u32 width = params.width;
    const u32 height = params.height;
    result.tonemap_op = params.tonemap;

    const FGResourceHandle hdr_scene = ImportOrCreateFxTexture(fg, params.external_hdr_scene, width, height,
                                                               rhi::TextureFormat::RGBA16Float, "fx_hdr");
    const FGResourceHandle scene_depth = ImportOrCreateFxTexture(fg, params.external_scene_depth, width, height,
                                                                 rhi::TextureFormat::D32Float, "fx_depth");
    const FGResourceHandle scene_emissive = ImportOrCreateFxTexture(fg, params.external_emissive, width, height,
                                                                    rhi::TextureFormat::RGBA16Float, "fx_emissive");
    const FGResourceHandle ldr_output =
        ImportOrCreateFxTexture(fg, params.external_output_target, width, height, m_output_format, "fx_ldr_out");

    result.hdr_scene = hdr_scene;
    result.ldr_output = ldr_output;

    // 1. Holographic Radiance Cascades GI merge chain (far-to-near, half-res RGBA16Float).
    AddRadianceCascadePasses(fg, width, height, scene_emissive, scene_depth, params,
                             FxCascadeResources{m_radiance_pso, m_linear, m_nearest, m_black_tex}, result);

    // 2. GPU Compute / Batched Particle pass into HDR scene target.
    if (params.enable_particles && params.particles != nullptr) {
        if (params.enable_compute_particles && m_particle_compute_pso.Valid()) {
            const GpuDispatchIndirectArgs dispatch = params.particles->DispatchIndirectArgs();
            if (dispatch.group_x > 0u) {
                const std::array<FGResourceAccess, 1> sim_acc{{{hdr_scene, FGAccess::ReadWrite}}};
                fg.AddPass(FGPassDesc{
                    "fx_part_sim",
                    Span<const FGResourceAccess>{sim_acc},
                    false,
                    fg.AllocCallback(
                        [pso = m_particle_compute_pso, dispatch](rhi::Device& dev, rhi::CommandListHandle cmd) {
                            if (dev.CmdBeginComputePass(cmd, rhi::ComputePassDesc{"fx_part_sim"})) {
                                dev.CmdBindComputePipeline(cmd, pso);
                                dev.CmdDispatch(cmd, dispatch.group_x, dispatch.group_y, dispatch.group_z);
                                dev.CmdEndComputePass(cmd);
                            }
                        }),
                });
                result.compute_dispatched = true;
            }
        }

        const u32 staged = StageParticles(device, *params.particles);
        result.particle_quads_staged = staged;
        if (staged > 0u) {
            const u32 vert_count = staged * kParticleQuadVerts;
            const std::array<FGResourceAccess, 1> part_acc{{{hdr_scene, FGAccess::ReadWrite}}};
            fg.AddPass(FGPassDesc{
                "fx_particles",
                Span<const FGResourceAccess>{part_acc},
                false,
                fg.AllocCallback([&fg, hdr_scene, vert_count, pso = m_particle_pso, vb = m_particle_vb,
                                  white = m_white_tex,
                                  near_s = m_nearest](rhi::Device& dev, rhi::CommandListHandle cmd) {
                    const std::array targets{fg.PhysicalTexture(hdr_scene)};
                    dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"fx_particles", targets, {}, false, Vec4{0.0f}});
                    dev.CmdBindPipeline(cmd, pso);
                    (void)dev.CmdBindFragmentSampler(cmd, white, near_s, 0u);
                    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
                    dev.CmdDraw(cmd, vert_count, 1u);
                    dev.CmdEndPass(cmd);
                }),
            });
        }
    }

    // 3. Linear HDR Tonemapping & GI Composite pass -> LDR output (side_effect = true).
    AddCompositePass(fg, hdr_scene, result.gi_radiance, ldr_output, params, m_tonemap_pso, m_linear, m_black_tex);
    return result;
}

} // namespace client
