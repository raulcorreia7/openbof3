#pragma once

// Opt-in hardware-wired Next-Gen FX FrameGraph (engine_client_fx, OPENBOF_ENABLE_NEXTGEN_FX=ON):
//   - 5-level Holographic Radiance Cascades GI merge chain (post/radiance_cascades.frag)
//   - GPU compute dispatch + batched additive particle pass (GpuParticleSystem -> HDR target)
//   - Linear HDR tonemapping & GI composite (TonemapOperator::{Bypass, KhronosPbrNeutral, AgX, Aces20})
// Zero steady-state heap allocations; 0 bytes linked into engine_client when OPENBOF_ENABLE_NEXTGEN_FX=OFF.

#include <engine/client/frame_graph.hpp>
#include <engine/client/gi_volumetrics.hpp>
#include <engine/client/gpu_particles.hpp>
#include <engine/core/math.hpp>
#include <engine/rhi/rhi.hpp>

#include <vector>

namespace rhi {
class ShaderCache;
}

namespace client {

inline constexpr usize kDefaultFxMaxParticles = 1024u;
inline constexpr f32 kDefaultFxGiStrength = 0.85f;
inline constexpr f32 kDefaultFxGiEmissiveGain = 1.5f;
inline constexpr f32 kDefaultFxVignetteIntensity = 0.12f;
inline constexpr f32 kDefaultFxRayLengthUv = 0.035f;
inline constexpr f32 kDefaultFxCoarseWeight = 0.85f;
inline constexpr u32 kDefaultFxRaySteps = 6u;

struct NextGenFxFrameParams {
    u32 width = kDefaultHd2dTargetWidth;
    u32 height = kDefaultHd2dTargetHeight;
    TonemapOperator tonemap = TonemapOperator::AgX;
    f32 exposure = 1.0f;
    f32 contrast = 1.0f;
    f32 saturation = 1.0f;
    f32 gi_strength = kDefaultFxGiStrength;
    f32 gi_emissive_gain = kDefaultFxGiEmissiveGain;
    f32 vignette_intensity = kDefaultFxVignetteIntensity;
    u32 radiance_cascades = kRadianceCascadeLevels;
    bool enable_particles = true;
    bool enable_compute_particles = false;
    const GpuParticleSystem* particles = nullptr;
    rhi::TextureHandle external_hdr_scene{};
    rhi::TextureHandle external_scene_depth{};
    rhi::TextureHandle external_emissive{};
    rhi::TextureHandle external_output_target{};
};

struct NextGenFxBuildResult {
    FGResourceHandle hdr_scene{};
    FGResourceHandle gi_radiance{};
    FGResourceHandle ldr_output{};
    u32 active_cascades = 0u;
    u32 particle_quads_staged = 0u;
    bool compute_dispatched = false;
    TonemapOperator tonemap_op = TonemapOperator::Bypass;
};

struct FxParticleVertex {
    Vec3 position{0.0f};
    Vec2 texel{0.0f};
    Vec4 color{1.0f};
};

class NextGenFxGraph {
public:
    NextGenFxGraph() = default;
    ~NextGenFxGraph() = default;

    NextGenFxGraph(const NextGenFxGraph&) = delete;
    NextGenFxGraph& operator=(const NextGenFxGraph&) = delete;

    [[nodiscard]] bool Initialize(rhi::Device& device,
                                  rhi::TextureFormat output_format = rhi::TextureFormat::RGBA8Unorm,
                                  usize max_particles = kDefaultFxMaxParticles,
                                  rhi::ShaderCache* external_cache = nullptr);
    void Shutdown(rhi::Device& device) noexcept;

    [[nodiscard]] bool IsReady() const noexcept { return m_ready; }
    [[nodiscard]] usize MaxParticles() const noexcept { return m_max_particles; }

    // Appends Holographic Radiance Cascades GI, GPU compute/batched particles, and HDR tonemapping
    // passes into `fg` with zero steady-state heap allocations.
    [[nodiscard]] NextGenFxBuildResult Build(FrameGraph& fg, rhi::Device& device,
                                             const NextGenFxFrameParams& params) noexcept;

private:
    [[nodiscard]] u32 StageParticles(rhi::Device& device, const GpuParticleSystem& particles) noexcept;

    rhi::PipelineHandle m_radiance_pso{};
    rhi::PipelineHandle m_particle_pso{};
    rhi::PipelineHandle m_particle_compute_pso{};
    rhi::PipelineHandle m_tonemap_pso{};
    rhi::SamplerHandle m_linear{};
    rhi::SamplerHandle m_nearest{};
    rhi::TextureHandle m_black_tex{};
    rhi::TextureHandle m_white_tex{};
    rhi::BufferHandle m_particle_vb{};
    std::vector<FxParticleVertex> m_particle_verts;
    usize m_max_particles = 0u;
    rhi::TextureFormat m_output_format = rhi::TextureFormat::RGBA8Unorm;
    bool m_ready = false;
};

} // namespace client
