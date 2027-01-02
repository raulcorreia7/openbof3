#include <engine/vfx/lights.hpp>

#include <algorithm>
#include <cmath>

namespace vfx {
namespace {

[[nodiscard]] u64 HashWorldBin(FVec3 pos, u32 cast_id) noexcept {
    const i32 bx = static_cast<i32>(std::floor(pos.x / kDefaultLightBinM));
    const i32 by = static_cast<i32>(std::floor(pos.y / kDefaultLightBinM));
    const i32 bz = static_cast<i32>(std::floor(pos.z / kDefaultLightBinM));
    u64 key = static_cast<u64>(static_cast<u32>(bx)) * 73856093ULL;
    key ^= static_cast<u64>(static_cast<u32>(by)) * 19349663ULL;
    key ^= static_cast<u64>(static_cast<u32>(bz)) * 83492791ULL;
    key ^= static_cast<u64>(cast_id) * 2654435761ULL;
    return key;
}

[[nodiscard]] f32 SlewTowards(f32 current, f32 target, f32 dt_sec) noexcept {
    const f32 tau = target >= current ? kLightAttackTauSec : kLightReleaseTauSec;
    const f32 k = 1.0f - std::exp(-std::max(dt_sec, 0.0f) / std::max(tau, 1.0e-4f));
    return current + (target - current) * std::clamp(k, 0.0f, 1.0f);
}

[[nodiscard]] ActiveWorldLight* FindOrAllocLightSlot(std::span<ActiveWorldLight, kMaxWorldLights> slots, u32 light_id,
                                                     u32 cast_id, f32 energy, f32 e_on) noexcept {
    for (auto& s : slots) {
        if (s.active && s.light_id == light_id) return &s;
    }
    if (energy < e_on) return nullptr;
    for (auto& s : slots) {
        if (s.active) continue;
        s.active = true;
        s.sustained = false;
        s.light_id = light_id;
        s.cast_id = cast_id;
        s.intensity = 0.0f;
        s.lock_ticks = kLightHysteresisLockTicks;
        return &s;
    }
    return nullptr;
}

void SlewAndPruneSlots(std::span<ActiveWorldLight, kMaxWorldLights> slots, f32 dt_sec) noexcept {
    for (auto& s : slots) {
        if (!s.active) continue;
        s.intensity = SlewTowards(s.intensity, s.target_intensity, dt_sec);
        if (s.target_intensity <= 0.0f && s.intensity < 1.0e-3f && s.lock_ticks == 0u) s = ActiveWorldLight{};
    }
}

usize RankAndCapOutput(std::span<const ActiveWorldLight, kMaxWorldLights> slots, usize cap,
                       std::span<ActiveWorldLight> out_top_k, usize& out_shadowed) noexcept {
    std::array<usize, kMaxWorldLights> order{};
    usize count = 0u;
    for (usize i = 0u; i < slots.size(); ++i) {
        if (slots[i].active) order[count++] = i;
    }
    std::sort(order.begin(), order.begin() + static_cast<core::isize>(count), [&](usize a, usize b) noexcept {
        if (slots[a].intensity != slots[b].intensity) return slots[a].intensity > slots[b].intensity;
        return slots[a].light_id < slots[b].light_id;
    });
    const usize limit = std::min({count, cap, out_top_k.size()});
    usize shadowed = 0u;
    std::array<u32, kMaxShadowedTransients> shadowed_casts{};
    for (usize i = 0u; i < limit; ++i) {
        ActiveWorldLight out = slots[order[i]];
        if (out.flags.Has(LightFlag::Shadowed)) {
            const bool cast_used =
                out.cast_id != 0u &&
                std::find(shadowed_casts.begin(), shadowed_casts.begin() + static_cast<core::isize>(shadowed),
                          out.cast_id) != shadowed_casts.begin() + static_cast<core::isize>(shadowed);
            if (!cast_used && shadowed < kMaxShadowedTransients) {
                shadowed_casts[shadowed++] = out.cast_id;
            } else {
                out.flags.Clear(LightFlag::Shadowed);
            }
        }
        out_top_k[i] = out;
    }
    out_shadowed = shadowed;
    return limit;
}

} // namespace

f32 WindowedInverseSquare(f32 dist_m, f32 radius_m) noexcept {
    const f32 r = std::max(radius_m, 1.0e-3f);
    const f32 d2 = std::max(dist_m * dist_m, 1.0e-4f);
    const f32 ratio = dist_m / r;
    const f32 r4 = ratio * ratio * ratio * ratio;
    const f32 w = std::clamp(1.0f - r4, 0.0f, 1.0f);
    return (w * w) / d2;
}

void LightAggregator::SetCap(usize max_lights) noexcept {
    m_cap = std::min(max_lights, kMaxWorldLights);
}

void LightAggregator::Clear() noexcept {
    m_bins.fill(BinAccum{});
    m_slots.fill(ActiveWorldLight{});
    m_active_count = 0u;
    m_shadowed_count = 0u;
    m_tick = 0u;
}

void LightAggregator::BeginFrame() noexcept {
    m_bins.fill(BinAccum{});
    ++m_tick;
}

bool LightAggregator::Submit(const LightRequest& req) noexcept {
    if (m_cap == 0u || req.energy <= 0.0f || req.radius_m <= 0.0f) return false;
    const u64 key = HashWorldBin(req.pos, req.cast_id);

    BinAccum* dst = nullptr;
    usize cast_bins = 0u;
    for (auto& b : m_bins) {
        if (!b.used) continue;
        if (b.key == key) dst = &b;
        if (req.cast_id != 0u && b.cast_id == req.cast_id) ++cast_bins;
    }
    if (dst == nullptr && req.cast_id != 0u && cast_bins >= kMaxInjectedLightsPerCast) return false;
    if (dst == nullptr) {
        for (auto& b : m_bins) {
            if (b.used) continue;
            dst = &b;
            dst->used = true;
            dst->key = key;
            dst->cast_id = req.cast_id;
            dst->light_id = req.light_id != 0u ? req.light_id : static_cast<u32>(key & 0xFFFFFFFFu);
            dst->min_lifetime = req.lifetime_sec;
            break;
        }
    }
    if (dst == nullptr) return false;

    const f32 e = std::max(req.energy, 0.0f);
    dst->weighted_pos.x += req.pos.x * e;
    dst->weighted_pos.y += req.pos.y * e;
    dst->weighted_pos.z += req.pos.z * e;
    dst->weighted_rgb.x += req.linear_rgb.x * e;
    dst->weighted_rgb.y += req.linear_rgb.y * e;
    dst->weighted_rgb.z += req.linear_rgb.z * e;
    dst->total_energy += e;
    dst->max_radius = std::max(dst->max_radius, req.radius_m);
    dst->min_lifetime = std::min(dst->min_lifetime, req.lifetime_sec);
    dst->flags |= req.flags;
    if (req.lifetime_sec < 0.2f) dst->flags.Set(LightFlag::DisableTemporal);
    return true;
}

usize LightAggregator::Resolve(const SceneQuery* scene, f32 dt_sec, std::span<ActiveWorldLight> out_top_k) noexcept {
    for (auto& s : m_slots) {
        s.target_intensity = 0.0f;
        if (s.lock_ticks > 0u) --s.lock_ticks;
    }
    for (const auto& b : m_bins) {
        if (!b.used || b.total_energy <= 0.0f) continue;
        auto* slot = FindOrAllocLightSlot(m_slots, b.light_id, b.cast_id, b.total_energy, m_e_on);
        if (slot == nullptr) continue;
        const bool keep =
            slot->sustained ? (b.total_energy >= kLightReleaseFactor * m_e_on) : (b.total_energy >= m_e_on);
        if (!keep && slot->lock_ticks == 0u) continue;
        const f32 inv_e = 1.0f / b.total_energy;
        slot->sustained = true;
        slot->pos = FVec3{b.weighted_pos.x * inv_e, b.weighted_pos.y * inv_e, b.weighted_pos.z * inv_e};
        slot->radius_m = b.max_radius;
        slot->linear_rgb = FVec3{b.weighted_rgb.x * inv_e, b.weighted_rgb.y * inv_e, b.weighted_rgb.z * inv_e};
        slot->target_intensity = b.total_energy;
        slot->last_seen_tick = m_tick;
        slot->flags = b.flags;
        if (scene != nullptr && slot->flags.Has(LightFlag::Occluded) &&
            scene->IsSegmentOccluded(slot->pos, FVec3{slot->pos.x, slot->pos.y + 0.25f, slot->pos.z},
                                     kLightOcclusionTaps)) {
            slot->target_intensity = 0.0f;
        }
    }
    SlewAndPruneSlots(m_slots, dt_sec);
    m_active_count = RankAndCapOutput(m_slots, m_cap, out_top_k, m_shadowed_count);
    return m_active_count;
}

} // namespace vfx
