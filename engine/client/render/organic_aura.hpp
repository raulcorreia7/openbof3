#pragma once

// Character-hugging organic status aura presentation tracker and std140 GPU contracts.
// Strictly game-agnostic: receives generic status aura cues via EngineVfxCue (kind == 2)
// and resolves stable phase, 0.40s/0.48s envelopes, and logical-resolution uniforms.

#include <engine/client/render/shader_contracts.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/core/color.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <type_traits>

namespace client::aura {

using core::f32;
using core::f64;
using core::i32;
using core::Span;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;
using core::Vec3;
using core::Vec4;

inline constexpr u32 kVfxCueKindStatusAura = 2u;
inline constexpr u32 kAuraLogicalMaxHeight = 540u;
inline constexpr f32 kAuraReachLogicalPx = 12.0f;
inline constexpr f32 kAuraFadeInSec = 0.40f;
inline constexpr f32 kAuraFadeOutSec = 0.48f;
inline constexpr f32 kAuraClockWrapSec = 16.0f;
inline constexpr f32 kAuraMaxRealStepSec = 0.05f;
inline constexpr f32 kAuraDefaultBodyHeightPx = 30.0f;
inline constexpr f32 kAuraMinBodyHeightPx = 6.0f;
inline constexpr u8 kAuraKindMin = 1u;
inline constexpr u8 kAuraKindMax = 7u;

inline constexpr u64 kDrawIdPayloadMaskLocal = (1ULL << 60u) - 1ULL;
inline constexpr u32 kAuraRgb24Mask = 0x00FF'FFFFu;
inline constexpr u32 kAuraKindShift = 24u;
inline constexpr u32 kAuraKindMask = 0x0Fu;
inline constexpr u32 kAuraEnemyBit = 1u << 28u;

[[nodiscard]] constexpr u32 PackAuraCueFlags(u32 rgb24, u8 kind, bool is_enemy) noexcept {
    return (rgb24 & kAuraRgb24Mask) | ((static_cast<u32>(kind) & kAuraKindMask) << kAuraKindShift) |
           (is_enemy ? kAuraEnemyBit : 0u);
}

[[nodiscard]] constexpr u32 AuraOwnerKeyFromDrawId(u64 draw_id) noexcept {
    const u64 payload = draw_id & kDrawIdPayloadMaskLocal;
    const u32 hi = static_cast<u32>(payload >> 32u);
    return hi != 0u ? hi : static_cast<u32>(payload);
}

[[nodiscard]] inline UVec2 ComputeAuraLogicalExtent(UVec2 rt_extent) noexcept {
    const u32 safe_x = std::max(1u, rt_extent.x);
    const u32 safe_y = std::max(1u, rt_extent.y);
    const u32 h = std::max(1u, std::min(safe_y, kAuraLogicalMaxHeight));
    const u32 w = std::max(
        1u, static_cast<u32>(std::lround(static_cast<f64>(h) * static_cast<f64>(safe_x) / static_cast<f64>(safe_y))));
    return UVec2{w, h};
}

[[nodiscard]] inline f32 DeriveStablePhaseRad(u32 identity) noexcept {
    const u64 h = core::Fnv1a64MixU64(core::kFnv1a64OffsetBasis, static_cast<u64>(identity) ^ 0x9E3779B97F4A7C15ULL);
    constexpr f64 kInv24 = 1.0 / 16777216.0;
    const f64 frac = static_cast<f64>(h & 0x00FF'FFFFULL) * kInv24;
    return static_cast<f32>(frac * (2.0 * std::numbers::pi));
}

struct DecodedAuraCue {
    u32 owner_key = 0u;
    f32 foot_x_norm = 0.5f;
    f32 support_y_norm = 0.5f;
    f32 view_z = 0.0f;
    f32 phase_rad = 0.0f;
    f32 body_height_px = kAuraDefaultBodyHeightPx;
    f32 clearance_px = 0.0f;
    f32 intensity = 0.0f;
    f32 secondary_strength = 0.0f;
    u32 rgb24 = 0u;
    u8 kind = 0u;
    bool is_enemy = false;
    bool valid = false;
};

[[nodiscard]] inline DecodedAuraCue DecodeAuraCue(const sim::VfxCue& cue, bool resolved = false) noexcept {
    DecodedAuraCue out{};
    if (cue.kind != kVfxCueKindStatusAura || cue.motif_id == 0u || cue.intensity <= 0.0f) return out;
    const u8 kind = static_cast<u8>((cue.flags >> kAuraKindShift) & kAuraKindMask);
    if ((!resolved && kind < kAuraKindMin) || kind > kAuraKindMax) return out;
    out.owner_key = cue.motif_id;
    out.foot_x_norm = std::clamp(cue.x, -0.25f, 1.25f);
    out.support_y_norm = std::clamp(cue.y, -0.25f, 1.25f);
    out.view_z = std::max(0.0f, cue.z);
    out.phase_rad = cue.target_x > 0.0f ? std::fmod(cue.target_x, 2.0f * std::numbers::pi_v<f32>)
                                        : DeriveStablePhaseRad(cue.motif_id);
    out.body_height_px = cue.target_y >= kAuraMinBodyHeightPx ? std::clamp(cue.target_y, kAuraMinBodyHeightPx, 160.0f)
                                                              : kAuraDefaultBodyHeightPx;
    out.clearance_px = std::max(0.0f, cue.target_z);
    out.intensity = std::clamp(cue.intensity, 0.0f, 1.0f);
    out.secondary_strength = std::clamp(cue.scale, 0.0f, 1.0f);
    out.rgb24 = cue.flags & kAuraRgb24Mask;
    out.kind = kind;
    out.is_enemy = (cue.flags & kAuraEnemyBit) != 0u;
    out.valid = true;
    return out;
}

[[nodiscard]] inline Vec3 Rgb24ToLinear(u32 rgb24) noexcept {
    constexpr f32 kInv255 = 1.0f / 255.0f;
    const f32 r = static_cast<f32>((rgb24 >> 16u) & 0xFFu) * kInv255;
    const f32 g = static_cast<f32>((rgb24 >> 8u) & 0xFFu) * kInv255;
    const f32 b = static_cast<f32>(rgb24 & 0xFFu) * kInv255;
    return Vec3{core::SrgbToLinear(r), core::SrgbToLinear(g), core::SrgbToLinear(b)};
}

[[nodiscard]] inline bool IsSharpPaletteSwap(u8 old_kind, u32 old_rgb24, u8 new_kind, u32 new_rgb24) noexcept {
    if (old_kind != new_kind) return true;
    const Vec3 a = Rgb24ToLinear(old_rgb24);
    const Vec3 b = Rgb24ToLinear(new_rgb24);
    const Vec3 d = a - b;
    return (d.x * d.x + d.y * d.y + d.z * d.z) > 0.12f;
}

struct AuraPresentationSlot {
    u32 owner_key = 0u;
    f32 foot_x_norm = 0.5f;
    f32 support_y_norm = 0.5f;
    f32 view_z = 0.0f;
    f32 hw_depth = 0.0f;
    f32 body_height_px = kAuraDefaultBodyHeightPx;
    f32 clearance_px = 0.0f;
    f32 phase_rad = 0.0f;
    f32 envelope = 0.0f;
    f32 intensity = 0.0f;
    f32 secondary_strength = 0.0f;
    u32 rgb24 = 0u;
    u8 kind = 0u;
    bool is_enemy = false;
    bool active = false;
    bool seen_this_frame = false;
    bool visible_this_frame = false;
    bool swapping_out = false;
    sim::AuraSample sample{};
    Vec4 bounds_px{0.0f, 0.0f, 0.0f, 0.0f}; // min_x, min_y, max_x, max_y in logical px
};

class AuraPresentationTracker {
public:
    static constexpr usize kMaxSlots = gfx::kMaxCombatantAnchors;

    void Reset() noexcept {
        for (auto& s : m_slots) s = {};
        m_clock_sec = 0.0f;
        m_pending_dt = 0.0f;
        m_active_count = 0u;
    }

    void StepClock(f32 dt_sec, bool muted) noexcept {
        if (!(dt_sec > 0.0f) || !std::isfinite(dt_sec)) return;
        const f32 clamped = std::clamp(dt_sec, 0.0f, kAuraMaxRealStepSec);
        m_pending_dt = std::min(m_pending_dt + clamped, kAuraMaxRealStepSec * 4.0f);
        if (!muted) {
            m_clock_sec = std::fmod(m_clock_sec + clamped, kAuraClockWrapSec);
        }
    }

    void UpdateFrame(Span<const DecodedAuraCue> cues, bool enabled, bool instant_unstepped,
                     Span<const sim::AuraSample> samples = {}) noexcept {
        if (!enabled) {
            Reset();
            return;
        }
        const f32 dt = m_pending_dt;
        m_pending_dt = 0.0f;
        const f32 fade_in_step = (dt > 0.0f) ? (dt / kAuraFadeInSec) : (instant_unstepped ? 1.0f : (1.0f / 24.0f));
        const f32 fade_out_step = (dt > 0.0f) ? (dt / kAuraFadeOutSec) : (1.0f / 29.0f);

        for (auto& s : m_slots) {
            // A resolved pose lives for exactly one page, including its envelope.
            if (s.sample.instance != 0u) s = {};
            s.seen_this_frame = false;
            s.visible_this_frame = false;
            s.hw_depth = 0.0f;
            s.bounds_px = Vec4{1e6f, 1e6f, -1e6f, -1e6f};
        }

        for (const DecodedAuraCue& cue : cues) {
            if (!cue.valid) continue;
            AuraPresentationSlot* slot = FindOrAllocSlot(cue.owner_key);
            if (slot == nullptr) continue;
            slot->seen_this_frame = true;
            slot->foot_x_norm = cue.foot_x_norm;
            slot->support_y_norm = cue.support_y_norm;
            slot->view_z = cue.view_z;
            slot->body_height_px = cue.body_height_px;
            slot->clearance_px = cue.clearance_px;
            slot->is_enemy = cue.is_enemy;

            const auto pose = std::ranges::find(samples, cue.owner_key, &sim::AuraSample::owner);
            if (pose != samples.end()) {
                slot->sample = *pose;
                slot->active = true;
                slot->owner_key = cue.owner_key;
                slot->swapping_out = false;
                slot->envelope = 1.0f;
                slot->intensity = 1.0f;
                slot->kind = cue.kind;
                slot->rgb24 = cue.rgb24;
                continue;
            }

            UpdateCueSlot(*slot, cue, fade_in_step, fade_out_step);
        }

        for (auto& s : m_slots) {
            if (!s.active || s.seen_this_frame) continue;
            s.envelope = std::max(0.0f, s.envelope - fade_out_step);
            if (s.envelope <= 0.0f) s = {};
        }
        CompactAndCount();
    }

    // Immediate release on despawn: drop any slot that has no visible actor draws in this frame.
    void PruneInvisibleOwners() noexcept {
        for (auto& s : m_slots) {
            if (s.active && !s.visible_this_frame) s = {};
        }
        CompactAndCount();
    }

    [[nodiscard]] i32 FindRow(u32 owner_key) const noexcept {
        if (owner_key == 0u) return -1;
        for (usize i = 0u; i < m_active_count; ++i) {
            if (m_slots[i].active && m_slots[i].owner_key == owner_key) return static_cast<i32>(i);
        }
        return -1;
    }

    [[nodiscard]] AuraPresentationSlot& Slot(usize idx) noexcept { return m_slots[idx]; }
    [[nodiscard]] const AuraPresentationSlot& Slot(usize idx) const noexcept { return m_slots[idx]; }
    [[nodiscard]] usize ActiveCount() const noexcept { return m_active_count; }
    [[nodiscard]] bool HasActive() const noexcept { return m_active_count > 0u; }
    [[nodiscard]] f32 ClockSec() const noexcept { return m_clock_sec; }

private:
    static void UpdateCueSlot(AuraPresentationSlot& slot, const DecodedAuraCue& cue, f32 fade_in_step,
                              f32 fade_out_step) noexcept {
        if (!slot.active) {
            slot.active = true;
            slot.owner_key = cue.owner_key;
            slot.phase_rad = cue.phase_rad;
            slot.kind = cue.kind;
            slot.rgb24 = cue.rgb24;
            slot.intensity = cue.intensity;
            slot.secondary_strength = cue.secondary_strength;
            slot.swapping_out = false;
            slot.envelope = std::min(1.0f, fade_in_step);
        } else if (IsSharpPaletteSwap(slot.kind, slot.rgb24, cue.kind, cue.rgb24) && slot.envelope > 0.05f) {
            slot.swapping_out = true;
            slot.envelope = std::max(0.0f, slot.envelope - fade_out_step);
            if (slot.envelope <= 0.05f) {
                slot.kind = cue.kind;
                slot.rgb24 = cue.rgb24;
                slot.intensity = cue.intensity;
                slot.secondary_strength = cue.secondary_strength;
                slot.swapping_out = false;
            }
        } else {
            slot.kind = cue.kind;
            slot.rgb24 = cue.rgb24;
            slot.intensity = cue.intensity;
            slot.secondary_strength = cue.secondary_strength;
            slot.swapping_out = false;
            slot.envelope = std::min(1.0f, slot.envelope + fade_in_step);
        }
    }

    [[nodiscard]] AuraPresentationSlot* FindOrAllocSlot(u32 owner_key) noexcept {
        for (auto& s : m_slots) {
            if (s.active && s.owner_key == owner_key) return &s;
        }
        for (auto& s : m_slots) {
            if (!s.active) return &s;
        }
        return nullptr;
    }

    void CompactAndCount() noexcept {
        usize write = 0u;
        for (usize i = 0u; i < kMaxSlots; ++i) {
            if (m_slots[i].active && m_slots[i].envelope > 0.0f) {
                if (write != i) {
                    m_slots[write] = m_slots[i];
                    m_slots[i] = {};
                }
                ++write;
            } else {
                m_slots[i] = {};
            }
        }
        m_active_count = write;
    }

    std::array<AuraPresentationSlot, kMaxSlots> m_slots{};
    f32 m_clock_sec = 0.0f;
    f32 m_pending_dt = 0.0f;
    usize m_active_count = 0u;
};

// GPU std140 UBOs for the logical-resolution organic aura passes.
struct alignas(16) AuraSeedBgUniforms {
    Vec4 logical_size_inv{}; // xy=logical size, zw=inv logical size
    Vec4 depth_params{};     // x=near_plane, y=far_plane, z=has_world_cam, w=anchor_count
    std::array<Vec4, gfx::kMaxCombatantAnchors> owner_depth_foot{}; // foot_x_px, support_y_px, hw_depth, linear_z
    std::array<Vec4, gfx::kMaxCombatantAnchors> owner_bounds{};     // min_x, min_y, max_x, max_y (expanded by 12 px)
};

struct alignas(16) AuraSeedActorUniforms {
    Vec4 params{}; // x=support_y_px, y=row_plus_1, z=inv_logical_w, w=inv_logical_h
};

struct alignas(16) AuraFieldUniforms {
    i32 size_x = 1;
    i32 size_y = 1;
    i32 vertical = 0;
    i32 reserved = 0;
};

// The CPU identity prefix never reaches the shader. Each GPU row is sixteen std140 vec4s.
struct alignas(16) TailoredAuraRow {
    std::array<Vec4, 16u> data{};
};

static_assert(sizeof(sim::AuraSample) == 288u && offsetof(sim::AuraSample, pose) == 32u);
static_assert(offsetof(sim::AuraSample, guard) == 48u && offsetof(sim::AuraSample, limits) == 80u);
static_assert(offsetof(sim::AuraSample, layer) == 96u && sizeof(sim::AuraSample::layer) == 192u);
static_assert(sizeof(TailoredAuraRow) == 256u);

[[nodiscard]] inline TailoredAuraRow PackTailoredAuraRow(sim::AuraSample sample, bool muted) noexcept {
    if (muted) {
        for (auto& layer : sample.layer) {
            layer.motion[1] = 0.0f;
            layer.motion[2] = 0.5f;
            layer.radiance[3] = std::min(layer.radiance[3], 0.011f);
        }
    }
    TailoredAuraRow row{};
    const auto bytes = std::as_bytes(std::span{&sample, 1u}).subspan(offsetof(sim::AuraSample, pose));
    std::memcpy(static_cast<void*>(row.data.data()), bytes.data(), bytes.size());
    return row;
}

struct alignas(16) AuraResolveUniforms {
    std::array<gfx::CombatantAnchorUbo, gfx::kMaxCombatantAnchors> combatants{};
    std::array<gfx::ShaderVec4, gfx::kMaxCombatantAnchors> aura_meta{};
    std::array<std::array<f32, 4u>, 2u> owner_hw_depth{};
    gfx::AuraStyleUbo aura_style{};
    gfx::LightingBudgetUbo lighting_budget{};
    gfx::ShaderVec4 resolve_params{}; // xy=logical_size, z=anchor_count, w=is_battle
    std::array<TailoredAuraRow, gfx::kMaxCombatantAnchors> tailored_rows{};
};

static_assert(std::is_standard_layout_v<AuraSeedBgUniforms> && std::is_trivially_copyable_v<AuraSeedBgUniforms>);
static_assert(sizeof(AuraSeedBgUniforms) == 224u && sizeof(AuraSeedBgUniforms) % 16u == 0u);
static_assert(std::is_standard_layout_v<AuraSeedActorUniforms> && std::is_trivially_copyable_v<AuraSeedActorUniforms>);
static_assert(sizeof(AuraSeedActorUniforms) == 16u);
static_assert(std::is_standard_layout_v<AuraFieldUniforms> && std::is_trivially_copyable_v<AuraFieldUniforms>);
static_assert(sizeof(AuraFieldUniforms) == 16u);
static_assert(std::is_standard_layout_v<AuraResolveUniforms> && std::is_trivially_copyable_v<AuraResolveUniforms>);
static_assert(sizeof(AuraResolveUniforms) == 2080u && sizeof(AuraResolveUniforms) % 16u == 0u);
static_assert(offsetof(AuraResolveUniforms, combatants) == 0u);
static_assert(offsetof(AuraResolveUniforms, aura_meta) == 288u);
static_assert(offsetof(AuraResolveUniforms, owner_hw_depth) == 384u);
static_assert(offsetof(AuraResolveUniforms, aura_style) == 416u);
static_assert(offsetof(AuraResolveUniforms, lighting_budget) == 464u);
static_assert(offsetof(AuraResolveUniforms, tailored_rows) == 544u);
static_assert(offsetof(AuraResolveUniforms, resolve_params) == 528u);

} // namespace client::aura
