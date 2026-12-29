#include <engine/sim/rng_modes.hpp>
#include <engine/sim/scaling_math.hpp>

#include <algorithm>

namespace sim {
namespace {

inline constexpr i32 kPercentMax = 100;
inline constexpr i32 kLuckyFavorBonusPct = 5;
inline constexpr f64 kClassicUnitScale = 1.0 / 32768.0;
inline constexpr u32 kSeedFoldShiftBits = 32u;
inline constexpr u32 kClassicHighWordShiftBits = 15u;

[[nodiscard]] u32 FoldSeed32(u64 seed) noexcept {
    const u64 mixed = core::SplitMix64(seed).NextU64();
    return static_cast<u32>(mixed ^ (mixed >> kSeedFoldShiftBits));
}

} // namespace

DeterministicRng::DeterministicRng(u64 seed, RngMode mode) noexcept
    : m_mode(mode), m_lcg_state(FoldSeed32(seed)), m_xoshiro(seed) {}

void DeterministicRng::Reseed(u64 seed) noexcept {
    m_lcg_state = FoldSeed32(seed);
    m_xoshiro = core::Xoshiro256PlusPlus(seed);
}

u32 DeterministicRng::NextClassic15() noexcept {
    m_lcg_state = (m_lcg_state * kClassicLcgMul) + kClassicLcgInc;
    return (m_lcg_state >> kClassicLcgShift) & kClassicLcgMask;
}

u32 DeterministicRng::NextU32() noexcept {
    if (m_mode == RngMode::Original) {
        const u32 hi = NextClassic15();
        const u32 lo = NextClassic15();
        return (hi << kClassicHighWordShiftBits) | lo;
    }
    return m_xoshiro.NextU32();
}

f64 DeterministicRng::NextUnit() noexcept {
    if (m_mode == RngMode::Original) {
        return static_cast<f64>(NextClassic15()) * kClassicUnitScale;
    }
    return m_xoshiro.NextF64();
}

u64 DeterministicRng::Range(u64 min_inc, u64 max_inc) noexcept {
    if (max_inc <= min_inc) return min_inc;
    if (m_mode == RngMode::Original) {
        const u64 span = (max_inc - min_inc) + 1u;
        return min_inc + (static_cast<u64>(NextClassic15()) % span);
    }
    return m_xoshiro.Range(min_inc, max_inc);
}

bool DeterministicRng::RollPercent(i32 pct, bool favored) noexcept {
    if (pct <= 0) return false;
    if (pct >= kPercentMax) return true;

    if (m_mode == RngMode::Original || m_mode == RngMode::RawModern) {
        const i32 roll = static_cast<i32>(Range(0u, static_cast<u64>(kPercentMax - 1)));
        return roll < pct;
    }

    i32 adjusted = pct;
    if (m_mode == RngMode::Lucky && favored) {
        adjusted = std::min(kPercentMax, pct + kLuckyFavorBonusPct);
    }
    const i64 smooth_pct = EvalTrueHit2rn(adjusted);
    const i32 roll = static_cast<i32>(Range(0u, static_cast<u64>(kPercentMax - 1)));
    return roll < static_cast<i32>(smooth_pct);
}

bool DeterministicRng::RollWithPity(PityAccumulator& pity, bool favored) noexcept {
    if (pity.ceiling <= 0) return false;
    const i32 base_threshold = pity.Threshold();
    i32 eff_threshold = base_threshold;
    if (m_mode == RngMode::Lucky && favored && pity.ceiling > 0) {
        const i32 bonus = std::max(1, (pity.ceiling * kLuckyFavorBonusPct) / kPercentMax);
        eff_threshold = std::min(pity.ceiling, base_threshold + bonus);
    }
    const i32 roll = static_cast<i32>(Range(0u, static_cast<u64>(pity.ceiling - 1)));
    if (roll < eff_threshold) {
        pity.Reset();
        return true;
    }
    (void)pity.RecordRoll(pity.ceiling);
    return false;
}

RngSnapshot DeterministicRng::SaveState() const noexcept {
    return RngSnapshot{
        .mode = m_mode,
        .lcg_state = m_lcg_state,
        .xoshiro_state = m_xoshiro.GetState(),
    };
}

void DeterministicRng::RestoreState(const RngSnapshot& snapshot) noexcept {
    m_mode = snapshot.mode;
    m_lcg_state = snapshot.lcg_state;
    m_xoshiro.SetState(snapshot.xoshiro_state);
}

} // namespace sim
