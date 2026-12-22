#include <engine/sim/rng_modes.hpp>

#include <algorithm>

namespace sim {
namespace {

inline constexpr i32 kPercentMax = 100;
inline constexpr i32 kLuckyFavorBonusPct = 5;
inline constexpr f64 kClassicUnitScale = 1.0 / 32768.0;

[[nodiscard]] u32 fold_seed_32(u64 seed) noexcept {
    const u64 mixed = core::SplitMix64(seed).next_u64();
    return static_cast<u32>(mixed ^ (mixed >> 32u));
}

} // namespace

DeterministicRng::DeterministicRng(u64 seed, RngMode mode) noexcept
    : mode_(mode), lcg_state_(fold_seed_32(seed)), xoshiro_(seed) {}

void DeterministicRng::reseed(u64 seed) noexcept {
    lcg_state_ = fold_seed_32(seed);
    xoshiro_ = core::Xoshiro256PlusPlus(seed);
}

u32 DeterministicRng::next_classic_15() noexcept {
    lcg_state_ = (lcg_state_ * kClassicLcgMul) + kClassicLcgInc;
    return (lcg_state_ >> kClassicLcgShift) & kClassicLcgMask;
}

u32 DeterministicRng::next_u32() noexcept {
    if (mode_ == RngMode::Original) {
        const u32 hi = next_classic_15();
        const u32 lo = next_classic_15();
        return (hi << 15u) | lo;
    }
    return xoshiro_.next_u32();
}

f64 DeterministicRng::next_unit() noexcept {
    if (mode_ == RngMode::Original) {
        return static_cast<f64>(next_classic_15()) * kClassicUnitScale;
    }
    return xoshiro_.next_f64();
}

u64 DeterministicRng::range(u64 min_inc, u64 max_inc) noexcept {
    if (max_inc <= min_inc) return min_inc;
    if (mode_ == RngMode::Original) {
        const u64 span = (max_inc - min_inc) + 1u;
        return min_inc + (static_cast<u64>(next_classic_15()) % span);
    }
    return xoshiro_.range(min_inc, max_inc);
}

bool DeterministicRng::roll_percent(i32 pct, bool favored) noexcept {
    if (pct <= 0) return false;
    if (pct >= kPercentMax) return true;

    if (mode_ == RngMode::Original || mode_ == RngMode::RawModern) {
        const i32 roll = static_cast<i32>(range(0u, static_cast<u64>(kPercentMax - 1)));
        return roll < pct;
    }

    i32 adjusted = pct;
    if (mode_ == RngMode::Lucky && favored) {
        adjusted = std::min(kPercentMax, pct + kLuckyFavorBonusPct);
    }
    const i64 smooth_pct = eval_true_hit_2rn(adjusted);
    const i32 roll = static_cast<i32>(range(0u, static_cast<u64>(kPercentMax - 1)));
    return roll < static_cast<i32>(smooth_pct);
}

bool DeterministicRng::roll_with_pity(PityAccumulator& pity, bool favored) noexcept {
    if (pity.ceiling <= 0) return false;
    const i32 base_threshold = pity.threshold();
    i32 eff_threshold = base_threshold;
    if (mode_ == RngMode::Lucky && favored && pity.ceiling > 0) {
        const i32 bonus = std::max(1, (pity.ceiling * kLuckyFavorBonusPct) / kPercentMax);
        eff_threshold = std::min(pity.ceiling, base_threshold + bonus);
    }
    const i32 roll = static_cast<i32>(range(0u, static_cast<u64>(pity.ceiling - 1)));
    if (roll < eff_threshold) {
        pity.reset();
        return true;
    }
    (void)pity.record_roll(pity.ceiling);
    return false;
}

RngSnapshot DeterministicRng::save_state() const noexcept {
    return RngSnapshot{
        .mode = mode_,
        .lcg_state = lcg_state_,
        .xoshiro_state = xoshiro_.state(),
    };
}

void DeterministicRng::restore_state(const RngSnapshot& snapshot) noexcept {
    mode_ = snapshot.mode;
    lcg_state_ = snapshot.lcg_state;
    xoshiro_.set_state(snapshot.xoshiro_state);
}

} // namespace sim
