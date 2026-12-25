#pragma once

// 4-mode deterministic RNG built on core::Xoshiro256PlusPlus with snapshot round-trip.

#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/sim/scaling_math.hpp>

namespace sim {

using core::f64;
using core::i32;
using core::u32;
using core::u64;
using core::u8;
using core::Xoshiro256PlusPlus;

enum class RngMode : u8 {
    Original = 0,
    Modern = 1,
    Lucky = 2,
    RawModern = 3,
};

struct RngSnapshot {
    RngMode mode = RngMode::Modern;
    u32 lcg_state = 0u;
    core::Xoshiro256PlusPlus::State xoshiro_state{};

    constexpr bool operator==(const RngSnapshot&) const noexcept = default;
};

class DeterministicRng {
public:
    explicit DeterministicRng(u64 seed = 0u, RngMode mode = RngMode::Modern) noexcept;

    void Reseed(u64 seed) noexcept;
    void SetMode(RngMode mode) noexcept { m_mode = mode; }
    [[nodiscard]] RngMode Mode() const noexcept { return m_mode; }

    [[nodiscard]] u32 NextU32() noexcept;
    [[nodiscard]] f64 NextUnit() noexcept;
    [[nodiscard]] u64 Range(u64 min_inc, u64 max_inc) noexcept;

    // Evaluates a [0, 100] percent check. Modern/Lucky apply 2RN True Hit smoothing;
    // Lucky adds a mild player-favorable bias when `favored` is true.
    [[nodiscard]] bool RollPercent(i32 pct, bool favored = false) noexcept;

    // Evaluates a pity-protected check against `pity.ceiling` and updates miss counter.
    [[nodiscard]] bool RollWithPity(PityAccumulator& pity, bool favored = false) noexcept;

    [[nodiscard]] RngSnapshot SaveState() const noexcept;
    void RestoreState(const RngSnapshot& snapshot) noexcept;

private:
    static constexpr u32 kClassicLcgMul = 1103515245u;
    static constexpr u32 kClassicLcgInc = 12345u;
    static constexpr u32 kClassicLcgShift = 16u;
    static constexpr u32 kClassicLcgMask = 0x7FFFu;

    [[nodiscard]] u32 NextClassic15() noexcept;

    RngMode m_mode = RngMode::Modern;
    u32 m_lcg_state = 0u;
    core::Xoshiro256PlusPlus m_xoshiro;
};

} // namespace sim
