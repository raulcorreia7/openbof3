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

    [[nodiscard]] core::usize Index(core::usize count) noexcept {
        return count == 0u ? 0u : static_cast<core::usize>(Range(0u, static_cast<u64>(count - 1u)));
    }

    [[nodiscard]] i32 RangeI32(i32 min_inc, i32 max_inc) noexcept {
        if (max_inc <= min_inc) return min_inc;
        const u64 span = static_cast<u64>(static_cast<core::i64>(max_inc) - static_cast<core::i64>(min_inc));
        return static_cast<i32>(static_cast<core::i64>(min_inc) + static_cast<core::i64>(Range(0u, span)));
    }

    [[nodiscard]] u32 RangeU32(u32 min_inc, u32 max_inc) noexcept { return static_cast<u32>(Range(min_inc, max_inc)); }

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
