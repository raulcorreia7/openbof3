#include "nextgen_pipeline_internal.hpp"

namespace client {

namespace {

template <class T> void SyncSlot(core::Opt<T>& slot, bool want, auto&& init_fn) {
    if (want) {
        if (!slot.has_value()) {
            init_fn(slot.emplace());
        }
    } else {
        slot.reset();
    }
}

template <class T> void ResetIfDisabled(core::Opt<T>& slot, core::u32 mask, NextGenSubsystem s) noexcept {
    if ((mask & SubsystemBit(s)) == 0u) slot.reset();
}

} // namespace

bool NextGenPipeline::IsSubsystemEnabled(NextGenSubsystem subsystem) const noexcept {
    return (m_impl->subsystem_mask & SubsystemBit(subsystem)) != 0u;
}

void NextGenPipeline::SetSubsystemMask(core::u32 mask) {
    m_impl->subsystem_mask = mask & kNextGenSubsystemsAll;
    ApplySubsystemMask();
    (void)RebuildFrameGraph();
}

void NextGenPipeline::EnableSubsystem(NextGenSubsystem subsystem) {
    const core::u32 bit = SubsystemBit(subsystem);
    if ((m_impl->subsystem_mask & bit) != 0u) return;
    m_impl->subsystem_mask |= bit;
    ApplySubsystemMask();
    if (subsystem == NextGenSubsystem::ShadowAtlas || subsystem == NextGenSubsystem::VirtualShadowMap ||
        subsystem == NextGenSubsystem::LightingGi) {
        (void)RebuildFrameGraph();
    }
}

void NextGenPipeline::DisableSubsystem(NextGenSubsystem subsystem) noexcept {
    const core::u32 bit = SubsystemBit(subsystem);
    if ((m_impl->subsystem_mask & bit) == 0u) return;
    m_impl->subsystem_mask &= ~bit;
    ResetIfDisabled(m_impl->batcher, m_impl->subsystem_mask, NextGenSubsystem::DrawBatcher);
    ResetIfDisabled(m_impl->gpu_particles, m_impl->subsystem_mask, NextGenSubsystem::GpuParticles);
    ResetIfDisabled(m_impl->anim_graph, m_impl->subsystem_mask, NextGenSubsystem::AnimGraph);
    ResetIfDisabled(m_impl->facial, m_impl->subsystem_mask, NextGenSubsystem::Facial);
    ResetIfDisabled(m_impl->camera_shake, m_impl->subsystem_mask, NextGenSubsystem::CameraShake);
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) m_impl->materials = {};
}

void NextGenPipeline::ApplySubsystemMask() {
    SyncSlot(m_impl->batcher, IsSubsystemEnabled(NextGenSubsystem::DrawBatcher),
             [this](DrawBatcher& b) { b.Reserve(m_impl->config.draw_packet_capacity); });
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) m_impl->materials = {};
    SyncSlot(m_impl->gpu_particles, IsSubsystemEnabled(NextGenSubsystem::GpuParticles), [this](GpuParticleSystem& p) {
        p.Reserve(m_impl->config.gpu_particle_capacity);
        p.SetPreset(MakeSparkEmitterPreset());
    });
    SyncSlot(m_impl->camera_shake, IsSubsystemEnabled(NextGenSubsystem::CameraShake),
             [this](CameraShake& c) { c.SetScreenShakeScale(m_impl->config.accessibility.screen_shake_scale); });
    SyncSlot(m_impl->anim_graph, IsSubsystemEnabled(NextGenSubsystem::AnimGraph), [](AnimGraph&) {});
    SyncSlot(m_impl->facial, IsSubsystemEnabled(NextGenSubsystem::Facial), [](FacialRig&) {});
}

core::usize NextGenPipeline::ActiveSubsystemBytes() const noexcept {
    core::usize total = 0u;
    if (m_impl->batcher) total += sizeof(DrawBatcher) + m_impl->batcher->Capacity() * sizeof(DrawPacket);
    if (m_impl->gpu_particles) {
        total += sizeof(GpuParticleSystem) + m_impl->gpu_particles->Capacity() * sizeof(GpuParticle) * 2u;
    }
    if (m_impl->camera_shake) total += sizeof(CameraShake);
    if (m_impl->anim_graph) total += sizeof(AnimGraph);
    if (m_impl->facial) total += sizeof(FacialRig);
    return total;
}

const DrawBatcher* NextGenPipeline::TryBatcher() const noexcept {
    return m_impl->batcher ? &(*m_impl->batcher) : nullptr;
}
const GpuParticleSystem* NextGenPipeline::TryGpuParticles() const noexcept {
    return m_impl->gpu_particles ? &(*m_impl->gpu_particles) : nullptr;
}
const CameraShake* NextGenPipeline::TryShake() const noexcept {
    return m_impl->camera_shake ? &(*m_impl->camera_shake) : nullptr;
}
const AnimGraph* NextGenPipeline::TryAnimation() const noexcept {
    return m_impl->anim_graph ? &(*m_impl->anim_graph) : nullptr;
}
const FacialRig* NextGenPipeline::TryFacial() const noexcept {
    return m_impl->facial ? &(*m_impl->facial) : nullptr;
}

DrawBatcher& NextGenPipeline::Batcher() {
    EnableSubsystem(NextGenSubsystem::DrawBatcher);
    return *m_impl->batcher;
}

GpuParticleSystem& NextGenPipeline::GpuParticles() {
    EnableSubsystem(NextGenSubsystem::GpuParticles);
    return *m_impl->gpu_particles;
}

CameraShake& NextGenPipeline::Shake() {
    EnableSubsystem(NextGenSubsystem::CameraShake);
    return *m_impl->camera_shake;
}

AnimGraph& NextGenPipeline::Animation() {
    EnableSubsystem(NextGenSubsystem::AnimGraph);
    return *m_impl->anim_graph;
}

FacialRig& NextGenPipeline::Facial() {
    EnableSubsystem(NextGenSubsystem::Facial);
    return *m_impl->facial;
}

} // namespace client
