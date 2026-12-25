#pragma once

// Canonical 32-bit PS1 retail GameRand LCG (seed = seed * 0x41C64E6D + 0x3039) as default,
// with explicit opt-in ModernXoshiro mode. Fixes config rng_mode == 0 defaulting to retail Classic.

#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/sim/rng_modes.hpp>

namespace bof3::core {

using ::core::f64;
using ::core::i32;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr u32 kRetailLcgMul = 0x41C64E6Du;
inline constexpr u32 kRetailLcgInc = 0x3039u;
inline constexpr u32 kRetailLcgShift = 16u;
inline constexpr u32 kRetailLcgMask = 0x7FFFu;

enum class RngPolicy : u8 {
    RetailClassic = 0,
    ModernXoshiro = 1,
};

struct GameRandSnapshot {
    RngPolicy policy = RngPolicy::RetailClassic;
    u32 lcg_seed = 0u;
    ::core::Xoshiro256PlusPlus::State xoshiro_state{};

    [[nodiscard]] constexpr bool operator==(const GameRandSnapshot&) const noexcept = default;
};

// Maps session config rng_mode byte to RngPolicy; 0 always selects RetailClassic.
[[nodiscard]] constexpr RngPolicy RngPolicyFromConfig(u8 config_rng_mode) noexcept {
    return config_rng_mode == 0u ? RngPolicy::RetailClassic : RngPolicy::ModernXoshiro;
}

// Maps session config rng_mode byte to sim::RngMode; 0 always selects sim::RngMode::Original.
[[nodiscard]] constexpr sim::RngMode SimRngModeFromConfig(u8 config_rng_mode) noexcept {
    switch (config_rng_mode) {
    case 0u:
        return sim::RngMode::Original;
    case 1u:
        return sim::RngMode::Modern;
    case 2u:
        return sim::RngMode::Lucky;
    case 3u:
        return sim::RngMode::RawModern;
    default:
        return sim::RngMode::Original;
    }
}

class GameRand {
public:
    explicit GameRand(u32 seed = 1u, RngPolicy policy = RngPolicy::RetailClassic) noexcept;

    void Reseed(u32 seed) noexcept;
    void SetPolicy(RngPolicy policy) noexcept { m_policy = policy; }
    [[nodiscard]] RngPolicy Policy() const noexcept { return m_policy; }
    [[nodiscard]] u32 RawSeed() const noexcept { return m_seed; }

    // Advances the 32-bit PS1 LCG once and returns the retail 15-bit value [0, 32767].
    [[nodiscard]] u32 Next15() noexcept;

    // Returns a 32-bit value (composed of two 15-bit draws in RetailClassic, or Xoshiro in Modern).
    [[nodiscard]] u32 NextU32() noexcept;

    // Returns a uniform integer in [min_inc, max_inc].
    [[nodiscard]] u32 Range(u32 min_inc, u32 max_inc) noexcept;

    // Retail 1RN percent roll in [0, 100]: returns true when roll(0..99) < pct.
    [[nodiscard]] bool RollPercent(i32 pct) noexcept;

    [[nodiscard]] f64 NextUnit() noexcept;

    [[nodiscard]] GameRandSnapshot SaveState() const noexcept;
    void RestoreState(const GameRandSnapshot& snapshot) noexcept;

private:
    RngPolicy m_policy = RngPolicy::RetailClassic;
    u32 m_seed = 1u;
    ::core::Xoshiro256PlusPlus m_xoshiro;
};

} // namespace bof3::core
