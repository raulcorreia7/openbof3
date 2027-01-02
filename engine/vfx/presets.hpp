#pragma once

#include <engine/core/memory/arena.hpp>
#include <engine/vfx/particles.hpp>
#include <engine/vfx/types.hpp>

#include <array>
#include <span>
#include <string_view>

namespace vfx {

struct PresetBudget {
    QualityPreset preset = QualityPreset::Vanilla;
    usize max_particles = 0u;
    u16 fluid_dim = 0u;
    u16 ripple_dim = 0u;
    usize light_cap = 0u;
    usize decal_cap = 0u;
    usize hero_sdf_cap = 0u;
    f32 vram_budget_mib = 0.0f;
    f32 frame_budget_1080p_ms = 0.0f;
    f32 frame_budget_1440p_ms = 0.0f;
    Flags<VfxCapability> caps{};
};

[[nodiscard]] PresetBudget ResolvePresetBudget(QualityPreset preset, HardwareTier tier = HardwareTier::TierA,
                                               bool reduced_motion = false) noexcept;

struct ActiveEffectInstance {
    u32 handle = 0u;
    EffectDesc desc{};
    StateSlot<SpellPhase> phase{SpellPhase::Idle};
    u32 phase_tick = 0u;
    u32 total_tick = 0u;
    bool active = false;
};

class EffectRunner {
public:
    void SetPreset(QualityPreset preset, HardwareTier tier = HardwareTier::TierA) noexcept;
    void Clear() noexcept;

    u32 Start(const EffectDesc& desc) noexcept;
    bool Stop(u32 handle) noexcept;
    void StepTick(ParticlePool& pool) noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept;
    [[nodiscard]] const ActiveEffectInstance* Find(u32 handle) const noexcept;
    [[nodiscard]] PresetBudget Budget() const noexcept { return m_budget; }

private:
    static constexpr usize kMaxActiveEffects = 32u;
    PresetBudget m_budget = ResolvePresetBudget(QualityPreset::Modern);
    std::array<ActiveEffectInstance, kMaxActiveEffects> m_effects{};
    u32 m_next_gen = 1u;
};

struct AuditSnapshot {
    QualityPreset preset = QualityPreset::Vanilla;
    HardwareTier tier = HardwareTier::TierA;
    usize live_particles = 0u;
    usize particle_capacity = 0u;
    usize active_lights = 0u;
    usize active_decals = 0u;
    usize active_ribbons = 0u;
    usize fluid_bytes = 0u;
    u32 field_epoch = 0u;
    f32 max_hue_delta_deg = 0.0f;
    u32 steady_heap_allocs = 0u;
};

// Formats canonical audit JSON into caller-provided buffer (zero heap allocations).
[[nodiscard]] std::string_view FormatAuditSnapshotJson(const AuditSnapshot& snap, std::span<char> out_buf) noexcept;

// Minimal TOML v2 recipe parser allocating scratch strictly from core::Arena.
[[nodiscard]] bool ParseEffectDescToml(std::string_view text, core::Arena& arena, EffectDesc& out_desc) noexcept;

} // namespace vfx
