#include <engine/vfx/presets.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ranges>

namespace vfx {
namespace {

[[nodiscard]] u32 ParseU32(std::string_view v, u32 fallback) noexcept {
    char buf[32]{};
    const usize n = std::min(v.size(), sizeof(buf) - 1u);
    std::copy_n(v.data(), n, buf);
    char* end = nullptr;
    const unsigned long val = std::strtoul(buf, &end, 0);
    return end != buf ? static_cast<u32>(val) : fallback;
}

[[nodiscard]] f32 ParseF32(std::string_view v, f32 fallback) noexcept {
    char buf[32]{};
    const usize n = std::min(v.size(), sizeof(buf) - 1u);
    std::copy_n(v.data(), n, buf);
    char* end = nullptr;
    const float val = std::strtof(buf, &end);
    return end != buf ? val : fallback;
}

[[nodiscard]] std::string_view TrimAscii(std::string_view s) noexcept {
    const auto not_ws = [](char c) noexcept { return c != ' ' && c != '\t' && c != '\r'; };
    const usize first = static_cast<usize>(std::ranges::find_if(s, not_ws) - s.begin());
    s.remove_prefix(first);
    while (!s.empty() && !not_ws(s.back())) s.remove_suffix(1u);
    return s;
}

} // namespace

PresetBudget ResolvePresetBudget(QualityPreset preset, HardwareTier tier, bool reduced_motion) noexcept {
    using C = VfxCapability;
    PresetBudget out{};
    out.preset = preset;
    if (preset == QualityPreset::Vanilla) return out;

    // Tier B caps Diorama down to Modern.
    const QualityPreset effective =
        (preset == QualityPreset::Diorama && tier == HardwareTier::TierB) ? QualityPreset::Modern : preset;
    out.preset = effective;

    switch (effective) {
    case QualityPreset::Classic:
        out.max_particles = 1024u;
        out.light_cap = 8u;
        out.decal_cap = 32u;
        out.vram_budget_mib = 2.0f;
        out.frame_budget_1080p_ms = tier == HardwareTier::TierA ? 0.15f : 0.20f;
        out.frame_budget_1440p_ms = tier == HardwareTier::TierA ? 0.25f : 0.35f;
        out.caps = C::CpuSim | C::DynamicLights | C::Decals;
        break;
    case QualityPreset::Modern:
        out.max_particles = 4096u;
        out.fluid_dim = 64u;
        out.ripple_dim = 64u;
        out.light_cap = 32u;
        out.decal_cap = 64u;
        out.vram_budget_mib = 6.5f;
        out.frame_budget_1080p_ms = tier == HardwareTier::TierA ? 0.30f : 0.40f;
        out.frame_budget_1440p_ms = tier == HardwareTier::TierA ? 0.50f : 0.70f;
        out.caps = C::CpuSim | C::FluidGrid | C::RippleGrid | C::DynamicLights | C::Decals | C::Ribbons |
                   C::Distortion | C::SixWayLighting;
        break;
    case QualityPreset::Diorama:
        out.max_particles = 16384u;
        out.fluid_dim = 128u;
        out.ripple_dim = 128u;
        out.light_cap = 64u;
        out.decal_cap = 64u;
        out.hero_sdf_cap = 4u;
        out.vram_budget_mib = 14.12f;
        out.frame_budget_1080p_ms = 0.40f;
        out.frame_budget_1440p_ms = 0.70f;
        out.caps = C::GpuIndirect | C::CpuSim | C::FluidGrid | C::RippleGrid | C::DynamicLights | C::Decals |
                   C::Ribbons | C::Distortion | C::ShockwaveLens | C::HeroSdf | C::SixWayLighting | C::HalfResComposite;
        break;
    case QualityPreset::Vanilla:
        break;
    }

    if (reduced_motion) {
        out.caps.Clear(C::Distortion);
        out.caps.Clear(C::ShockwaveLens);
        out.caps.Set(C::ReducedMotion);
    }
    return out;
}

void EffectRunner::SetPreset(QualityPreset preset, HardwareTier tier) noexcept {
    m_budget = ResolvePresetBudget(preset, tier);
    if (preset == QualityPreset::Vanilla) Clear();
}

void EffectRunner::Clear() noexcept {
    for (auto& e : m_effects) e = ActiveEffectInstance{};
}

u32 EffectRunner::Start(const EffectDesc& desc) noexcept {
    if (m_budget.preset == QualityPreset::Vanilla) return 0u;
    for (usize i = 0u; i < m_effects.size(); ++i) {
        auto& e = m_effects[i];
        if (e.active) continue;
        const u32 gen = m_next_gen++;
        if (m_next_gen == 0u) m_next_gen = 1u;
        e.active = true;
        e.handle = (gen << 8u) | static_cast<u32>(i);
        e.desc = desc;
        e.phase.Reset(SpellPhase::Telegraph);
        e.phase_tick = 0u;
        e.total_tick = 0u;
        return e.handle;
    }
    return 0u;
}

bool EffectRunner::Stop(u32 handle) noexcept {
    const usize idx = static_cast<usize>(handle & 0xFFu);
    if (idx >= m_effects.size()) return false;
    auto& e = m_effects[idx];
    if (!e.active || e.handle != handle) return false;
    e.active = false;
    e.phase.Reset(SpellPhase::Idle);
    return true;
}

void EffectRunner::StepTick(ParticlePool& pool) noexcept {
    if (m_budget.preset == QualityPreset::Vanilla) return;
    for (auto& e : m_effects) {
        if (!e.active) continue;
        const SpellPhase cur = e.phase.Get();
        const usize p_idx = static_cast<usize>(cur) - 1u;
        if (p_idx >= e.desc.phase_ticks.size()) {
            e.active = false;
            continue;
        }
        if (e.phase_tick == 0u && cur == SpellPhase::Impact && pool.Capacity() > 0u) {
            const u32 count = std::min<u32>(std::max<u32>(e.desc.emitter_count, 1u) * 2u, 12u);
            for (u32 i = 0u; i < count; ++i) {
                const i16 vx = static_cast<i16>((SinQ15(i * 128u) * 3) >> 8);
                const i16 vz = static_cast<i16>((CosQ15(i * 128u) * 3) >> 8);
                (void)pool.Spawn(SpawnParams{
                    .vel = QVel3{vx, ToQ8(2.5f), vz},
                    .life_ticks = 24u,
                    .color_rgba = e.desc.element_ramp[2],
                    .effect_salt = e.desc.seed_salt,
                    .spawn_ordinal = i,
                    .kind = ParticleKind::Spark,
                });
            }
        }
        ++e.phase_tick;
        ++e.total_tick;
        if (e.phase_tick >= std::max<u32>(e.desc.phase_ticks[p_idx], 1u)) {
            e.phase_tick = 0u;
            if (cur == SpellPhase::Dissipate) {
                e.active = false;
                e.phase.Reset(SpellPhase::Idle);
            } else {
                const auto next = static_cast<SpellPhase>(static_cast<u8>(cur) + 1u);
                (void)e.phase.TransitionTo(next, [](SpellPhase a, SpellPhase b) noexcept {
                    return static_cast<u8>(b) == static_cast<u8>(a) + 1u;
                });
            }
        }
    }
}

usize EffectRunner::ActiveCount() const noexcept {
    return static_cast<usize>(std::ranges::count_if(m_effects, &ActiveEffectInstance::active));
}

const ActiveEffectInstance* EffectRunner::Find(u32 handle) const noexcept {
    const usize idx = static_cast<usize>(handle & 0xFFu);
    if (idx >= m_effects.size()) return nullptr;
    return (m_effects[idx].active && m_effects[idx].handle == handle) ? &m_effects[idx] : nullptr;
}

std::string_view FormatAuditSnapshotJson(const AuditSnapshot& snap, std::span<char> out_buf) noexcept {
    if (out_buf.empty()) return {};
    const int n = std::snprintf(
        out_buf.data(), out_buf.size(),
        "{\"preset\":%u,\"tier\":%u,\"live\":%zu,\"cap\":%zu,\"lights\":%zu,\"decals\":%zu,"
        "\"ribbons\":%zu,\"fluid_bytes\":%zu,\"epoch\":%u,\"hue_delta_deg\":%.3f,\"steady_allocs\":%u}",
        static_cast<unsigned>(snap.preset), static_cast<unsigned>(snap.tier), snap.live_particles,
        snap.particle_capacity, snap.active_lights, snap.active_decals, snap.active_ribbons, snap.fluid_bytes,
        snap.field_epoch, static_cast<double>(snap.max_hue_delta_deg), snap.steady_heap_allocs);
    if (n <= 0) return {};
    const usize len = std::min(static_cast<usize>(n), out_buf.size() - 1u);
    return std::string_view{out_buf.data(), len};
}

bool ParseEffectDescToml(std::string_view text, core::Arena& arena, EffectDesc& out_desc) noexcept {
    // Scratch copy inside caller arena proves zero heap allocation during hot reload.
    auto scratch = arena.AllocSpanNoZero<char>(text.size() + 1u);
    if (scratch.size() < text.size() + 1u) return false;
    std::copy_n(text.data(), text.size(), scratch.data());
    scratch[text.size()] = '\0';

    EffectDesc parsed{};
    usize pos = 0u;
    bool saw_field = false;
    while (pos < text.size()) {
        const usize nl = text.find('\n', pos);
        const std::string_view line =
            TrimAscii(text.substr(pos, nl == std::string_view::npos ? text.size() - pos : nl - pos));
        pos = nl == std::string_view::npos ? text.size() : nl + 1u;
        if (line.empty() || line.front() == '#' || line.front() == '[') continue;
        const usize eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view k = TrimAscii(line.substr(0u, eq));
        const std::string_view v = TrimAscii(line.substr(eq + 1u));
        if (k == "id") {
            parsed.id = ParseU32(v, 0u);
            saw_field = true;
        } else if (k == "seed_salt") {
            parsed.seed_salt = ParseU32(v, 0u);
        } else if (k == "emitters") {
            parsed.emitter_count = static_cast<u16>(std::min<u32>(ParseU32(v, 0u), 8u));
        } else if (k == "intensity") {
            parsed.intensity = ParseF32(v, 1.0f);
        } else if (k == "world_scale") {
            parsed.world_scale = ParseF32(v, 1.0f);
        } else if (k == "quality_hint") {
            parsed.quality_hint = static_cast<u8>(std::min<u32>(ParseU32(v, 2u), 3u));
        }
    }
    if (!saw_field) return false;
    out_desc = parsed;
    return true;
}

} // namespace vfx
