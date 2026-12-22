#pragma once

// 4-mode deterministic RNG built on core::Xoshiro256PlusPlus with snapshot round-trip.

#include <engine/base/rng.hpp>
#include <engine/base/scalars.hpp>
#include <engine/sim/scaling_math.hpp>

namespace sim {

using namespace core;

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

    void reseed(u64 seed) noexcept;
    void set_mode(RngMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] RngMode mode() const noexcept { return mode_; }

    [[nodiscard]] u32 next_u32() noexcept;
    [[nodiscard]] f64 next_unit() noexcept;
    [[nodiscard]] u64 range(u64 min_inc, u64 max_inc) noexcept;

    // Evaluates a [0, 100] percent check. Modern/Lucky apply 2RN True Hit smoothing;
    // Lucky adds a mild player-favorable bias when `favored` is true.
    [[nodiscard]] bool roll_percent(i32 pct, bool favored = false) noexcept;

    // Evaluates a pity-protected check against `pity.ceiling` and updates miss counter.
    [[nodiscard]] bool roll_with_pity(PityAccumulator& pity, bool favored = false) noexcept;

    [[nodiscard]] RngSnapshot save_state() const noexcept;
    void restore_state(const RngSnapshot& snapshot) noexcept;

private:
    static constexpr u32 kClassicLcgMul = 1103515245u;
    static constexpr u32 kClassicLcgInc = 12345u;
    static constexpr u32 kClassicLcgShift = 16u;
    static constexpr u32 kClassicLcgMask = 0x7FFFu;

    [[nodiscard]] u32 next_classic_15() noexcept;

    RngMode mode_ = RngMode::Modern;
    u32 lcg_state_ = 0u;
    core::Xoshiro256PlusPlus xoshiro_;
};

} // namespace sim
