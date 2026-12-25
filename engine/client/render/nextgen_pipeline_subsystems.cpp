#include <engine/client/nextgen_pipeline.hpp>

namespace client {

namespace {

#ifdef ENGINE_HAS_NEXTGEN_FX
[[nodiscard]] LightingQuality EffectiveQualityForTier(rhi::FeatureTier tier, LightingQuality desired) noexcept {
    if (tier == rhi::FeatureTier::Basic) return LightingQuality::Off;
    if (tier == rhi::FeatureTier::Standard) return std::min(desired, LightingQuality::Medium);
    if (tier == rhi::FeatureTier::High) return std::min(desired, LightingQuality::High);
    return desired;
}
#endif

template <class T> void SyncSlot(std::unique_ptr<T>& slot, bool want, auto&& init_fn) {
    if (want) {
        if (!slot) {
            slot = std::make_unique<T>();
            init_fn(*slot);
        }
    } else {
        slot.reset();
    }
}

#ifdef ENGINE_HAS_NEXTGEN_FX
[[nodiscard]] usize ShallowWaterBytes(const ShallowWaterSim& sim) noexcept {
    constexpr usize kScalarPlanes = 4u;
    const usize cells = static_cast<usize>(sim.Width()) * static_cast<usize>(sim.Height());
    return sizeof(ShallowWaterSim) + cells * (sizeof(f32) * kScalarPlanes + sizeof(Vec3));
}

[[nodiscard]] usize SmokeFireBytes(const SmokeFireSim& sim) noexcept {
    constexpr usize kScalarPlanes = 13u;
    const usize cells = static_cast<usize>(sim.Width()) * static_cast<usize>(sim.Height());
    return sizeof(SmokeFireSim) + cells * (sizeof(f32) * kScalarPlanes + sizeof(Vec3));
}
#endif

} // namespace

bool NextGenPipeline::IsSubsystemEnabled(NextGenSubsystem subsystem) const noexcept {
    return (m_subsystem_mask & SubsystemBit(subsystem)) != 0u;
}

void NextGenPipeline::SetSubsystemMask(u32 mask) {
    m_subsystem_mask = mask & kNextGenSubsystemsAll;
    ApplySubsystemMask();
    (void)RebuildFrameGraph();
}

void NextGenPipeline::EnableSubsystem(NextGenSubsystem subsystem) {
    const u32 bit = SubsystemBit(subsystem);
    if ((m_subsystem_mask & bit) != 0u) return;
    m_subsystem_mask |= bit;
    ApplySubsystemMask();
    if (subsystem == NextGenSubsystem::ShadowAtlas || subsystem == NextGenSubsystem::VirtualShadowMap ||
        subsystem == NextGenSubsystem::LightingGi) {
        (void)RebuildFrameGraph();
    }
}

template <class T> void ResetIfDisabled(std::unique_ptr<T>& slot, u32 mask, NextGenSubsystem s) noexcept {
    if ((mask & SubsystemBit(s)) == 0u) slot.reset();
}

void NextGenPipeline::DisableSubsystem(NextGenSubsystem subsystem) noexcept {
    const u32 bit = SubsystemBit(subsystem);
    if ((m_subsystem_mask & bit) == 0u) return;
    m_subsystem_mask &= ~bit;
    ResetIfDisabled(m_batcher, m_subsystem_mask, NextGenSubsystem::DrawBatcher);
#ifdef ENGINE_HAS_NEXTGEN_FX
    ResetIfDisabled(m_shadow_atlas, m_subsystem_mask, NextGenSubsystem::ShadowAtlas);
    ResetIfDisabled(m_vsm, m_subsystem_mask, NextGenSubsystem::VirtualShadowMap);
    ResetIfDisabled(m_sky_probe, m_subsystem_mask, NextGenSubsystem::SkyLight);
    ResetIfDisabled(m_lightmap, m_subsystem_mask, NextGenSubsystem::Lightmaps);
    ResetIfDisabled(m_water, m_subsystem_mask, NextGenSubsystem::ShallowWater);
    ResetIfDisabled(m_smoke_fire, m_subsystem_mask, NextGenSubsystem::SmokeFire);
    ResetIfDisabled(m_cloth, m_subsystem_mask, NextGenSubsystem::Cloth);
    if (!IsSubsystemEnabled(NextGenSubsystem::LightingGi)) m_gi_outputs = {};
    if (!m_sky_probe) {
        m_last_sky_intensity = -1.0f;
        m_last_sky_hour = -1.0f;
    }
#endif
    ResetIfDisabled(m_gpu_particles, m_subsystem_mask, NextGenSubsystem::GpuParticles);
    ResetIfDisabled(m_anim_graph, m_subsystem_mask, NextGenSubsystem::AnimGraph);
    ResetIfDisabled(m_facial, m_subsystem_mask, NextGenSubsystem::Facial);
    ResetIfDisabled(m_camera_shake, m_subsystem_mask, NextGenSubsystem::CameraShake);
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) m_materials = {};
}

void NextGenPipeline::ApplySubsystemMask() {
    SyncSlot(m_batcher, IsSubsystemEnabled(NextGenSubsystem::DrawBatcher),
             [this](DrawBatcher& b) { b.Reserve(m_config.draw_packet_capacity); });
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) m_materials = {};
#ifdef ENGINE_HAS_NEXTGEN_FX
    SyncSlot(m_shadow_atlas,
             IsSubsystemEnabled(NextGenSubsystem::ShadowAtlas) && m_shadow_backend == ShadowBackendKind::ShadowAtlas,
             [this](ShadowAtlas& s) {
                 s.Reset(ResolveShadowAtlasConfig(EffectiveQualityForTier(m_active_tier, m_effective_post.soft_shadows),
                                                  m_config.caps));
             });
    SyncSlot(m_vsm,
             IsSubsystemEnabled(NextGenSubsystem::VirtualShadowMap) &&
                 m_shadow_backend == ShadowBackendKind::VirtualShadowMap,
             [this](VirtualShadowMap& v) { v.Initialize(MakeVsmConfigForTier(m_active_tier)); });
    SyncSlot(m_sky_probe, IsSubsystemEnabled(NextGenSubsystem::SkyLight), [this](SkyLightProbe&) {
        m_last_sky_intensity = -1.0f;
        m_last_sky_hour = -1.0f;
        UpdateSkyIfNeeded(m_config.weather, m_config.weather_intensity, m_config.time_of_day_hours);
    });
    if (!IsSubsystemEnabled(NextGenSubsystem::Lightmaps)) m_lightmap.reset();
    if (!IsSubsystemEnabled(NextGenSubsystem::LightingGi)) m_gi_outputs = {};
    SyncSlot(m_water,
             IsSubsystemEnabled(NextGenSubsystem::ShallowWater) && m_config.water_grid_width > 0u &&
                 m_config.water_grid_height > 0u,
             [this](ShallowWaterSim& w) { w.Resize(m_config.water_grid_width, m_config.water_grid_height); });
    SyncSlot(m_smoke_fire,
             IsSubsystemEnabled(NextGenSubsystem::SmokeFire) && m_config.smoke_grid_width > 0u &&
                 m_config.smoke_grid_height > 0u,
             [this](SmokeFireSim& s) { s.Resize(m_config.smoke_grid_width, m_config.smoke_grid_height); });
    SyncSlot(m_cloth, IsSubsystemEnabled(NextGenSubsystem::Cloth), [](ClothSolver&) {});
#endif
    SyncSlot(m_gpu_particles, IsSubsystemEnabled(NextGenSubsystem::GpuParticles), [this](GpuParticleSystem& p) {
        p.Reserve(m_config.gpu_particle_capacity);
        p.SetPreset(MakeSparkEmitterPreset());
    });
    SyncSlot(m_camera_shake, IsSubsystemEnabled(NextGenSubsystem::CameraShake),
             [this](CameraShake& c) { c.SetScreenShakeScale(m_config.accessibility.screen_shake_scale); });
    SyncSlot(m_anim_graph, IsSubsystemEnabled(NextGenSubsystem::AnimGraph), [](AnimGraph&) {});
    SyncSlot(m_facial, IsSubsystemEnabled(NextGenSubsystem::Facial), [](FacialRig&) {});
}

usize NextGenPipeline::ActiveSubsystemBytes() const noexcept {
    usize total = 0u;
    if (m_batcher) total += sizeof(DrawBatcher) + m_batcher->Capacity() * sizeof(DrawPacket);
#ifdef ENGINE_HAS_NEXTGEN_FX
    if (m_shadow_atlas) total += sizeof(ShadowAtlas);
    if (m_vsm) total += sizeof(VirtualShadowMap);
    if (m_sky_probe) total += sizeof(SkyLightProbe);
    if (m_lightmap) total += sizeof(LightmapSet);
    if (m_water) total += ShallowWaterBytes(*m_water);
    if (m_smoke_fire) total += SmokeFireBytes(*m_smoke_fire);
    if (m_cloth) total += sizeof(ClothSolver) + m_cloth->ParticleCount() * sizeof(Vec3) * 2u;
#endif
    if (m_gpu_particles) {
        total += sizeof(GpuParticleSystem) + m_gpu_particles->Capacity() * sizeof(GpuParticle) * 2u;
    }
    if (m_camera_shake) total += sizeof(CameraShake);
    if (m_anim_graph) total += sizeof(AnimGraph);
    if (m_facial) total += sizeof(FacialRig);
    return total;
}

DrawBatcher& NextGenPipeline::Batcher() {
    EnableSubsystem(NextGenSubsystem::DrawBatcher);
    return *m_batcher;
}

#ifdef ENGINE_HAS_NEXTGEN_FX
ShadowAtlas& NextGenPipeline::Shadows() {
    if (!m_shadow_atlas) m_shadow_atlas = std::make_unique<ShadowAtlas>();
    m_subsystem_mask |= SubsystemBit(NextGenSubsystem::ShadowAtlas);
    return *m_shadow_atlas;
}

VirtualShadowMap& NextGenPipeline::Vsm() {
    if (!m_vsm) {
        m_vsm = std::make_unique<VirtualShadowMap>();
        m_vsm->Initialize(MakeVsmConfigForTier(m_active_tier));
    }
    m_subsystem_mask |= SubsystemBit(NextGenSubsystem::VirtualShadowMap);
    return *m_vsm;
}

ShallowWaterSim& NextGenPipeline::Water() {
    if (!m_water) {
        m_water = std::make_unique<ShallowWaterSim>();
        if (m_config.water_grid_width > 0u && m_config.water_grid_height > 0u) {
            m_water->Resize(m_config.water_grid_width, m_config.water_grid_height);
        }
    }
    m_subsystem_mask |= SubsystemBit(NextGenSubsystem::ShallowWater);
    return *m_water;
}

SmokeFireSim& NextGenPipeline::SmokeFire() {
    if (!m_smoke_fire) {
        m_smoke_fire = std::make_unique<SmokeFireSim>();
        if (m_config.smoke_grid_width > 0u && m_config.smoke_grid_height > 0u) {
            m_smoke_fire->Resize(m_config.smoke_grid_width, m_config.smoke_grid_height);
        }
    }
    m_subsystem_mask |= SubsystemBit(NextGenSubsystem::SmokeFire);
    return *m_smoke_fire;
}

ClothSolver& NextGenPipeline::Cloth() {
    EnableSubsystem(NextGenSubsystem::Cloth);
    return *m_cloth;
}
#endif

GpuParticleSystem& NextGenPipeline::GpuParticles() {
    EnableSubsystem(NextGenSubsystem::GpuParticles);
    return *m_gpu_particles;
}

CameraShake& NextGenPipeline::Shake() {
    EnableSubsystem(NextGenSubsystem::CameraShake);
    return *m_camera_shake;
}

AnimGraph& NextGenPipeline::Animation() {
    EnableSubsystem(NextGenSubsystem::AnimGraph);
    return *m_anim_graph;
}

FacialRig& NextGenPipeline::Facial() {
    EnableSubsystem(NextGenSubsystem::Facial);
    return *m_facial;
}

} // namespace client
