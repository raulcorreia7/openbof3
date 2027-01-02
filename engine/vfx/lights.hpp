#pragma once

#include <engine/vfx/types.hpp>

#include <array>
#include <span>

namespace vfx {

inline constexpr usize kMaxWorldLights = 64u;
inline constexpr usize kClassicLightCap = 8u;
inline constexpr usize kModernLightCap = 32u;
inline constexpr usize kMaxShadowedTransients = 4u;
inline constexpr usize kMaxInjectedLightsPerCast = 2u;
inline constexpr usize kMaxShadowedPerCast = 1u;
inline constexpr f32 kDefaultLightBinM = 1.5f;
inline constexpr u32 kLightHysteresisLockTicks = 3u;
inline constexpr f32 kLightReleaseFactor = 0.6f;
inline constexpr f32 kLightAttackTauSec = 0.025f;
inline constexpr f32 kLightReleaseTauSec = 0.160f;
inline constexpr u32 kLightOcclusionTaps = 8u;

enum class LightFlag : u8 {
    None = 0u,
    Shadowed = 1u << 0u,
    Transient = 1u << 1u,
    Occluded = 1u << 2u,
    DisableTemporal = 1u << 3u,
    ParticleDerived = 1u << 4u,
};
template <> inline constexpr bool kEnableBitmaskFlags<LightFlag> = true;

struct LightRequest {
    u32 light_id = 0u;
    u32 cast_id = 0u;
    FVec3 pos{};
    f32 radius_m = 3.0f;
    FVec3 linear_rgb{1.0f, 1.0f, 1.0f};
    f32 energy = 1.0f;
    f32 lifetime_sec = 0.5f;
    f32 flicker_amp = 0.0f;
    Flags<LightFlag> flags{};
};

struct ActiveWorldLight {
    u32 light_id = 0u;
    u32 cast_id = 0u;
    FVec3 pos{};
    f32 radius_m = 3.0f;
    FVec3 linear_rgb{1.0f, 1.0f, 1.0f};
    f32 intensity = 0.0f;
    f32 target_intensity = 0.0f;
    u32 lock_ticks = 0u;
    u32 last_seen_tick = 0u;
    bool active = false;
    bool sustained = false;
    Flags<LightFlag> flags{};
};

[[nodiscard]] f32 WindowedInverseSquare(f32 dist_m, f32 radius_m) noexcept;

class LightAggregator {
public:
    void SetCap(usize max_lights) noexcept;
    void SetOnThreshold(f32 e_on) noexcept { m_e_on = e_on > 0.0f ? e_on : 0.05f; }
    void Clear() noexcept;
    void BeginFrame() noexcept;

    bool Submit(const LightRequest& req) noexcept;
    usize Resolve(const SceneQuery* scene, f32 dt_sec, std::span<ActiveWorldLight> out_top_k) noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept { return m_active_count; }
    [[nodiscard]] usize ShadowedCount() const noexcept { return m_shadowed_count; }
    [[nodiscard]] usize Cap() const noexcept { return m_cap; }

private:
    struct BinAccum {
        u64 key = 0u;
        u32 cast_id = 0u;
        u32 light_id = 0u;
        FVec3 weighted_pos{};
        FVec3 weighted_rgb{};
        f32 total_energy = 0.0f;
        f32 max_radius = 0.0f;
        f32 min_lifetime = 1.0f;
        Flags<LightFlag> flags{};
        bool used = false;
    };

    usize m_cap = kMaxWorldLights;
    f32 m_e_on = 0.05f;
    u32 m_tick = 0u;
    usize m_active_count = 0u;
    usize m_shadowed_count = 0u;
    std::array<BinAccum, kMaxWorldLights> m_bins{};
    std::array<ActiveWorldLight, kMaxWorldLights> m_slots{};
};

} // namespace vfx
