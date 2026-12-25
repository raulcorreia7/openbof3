#include <bof3/systems/core/game_rand.hpp>

#include <utility>

namespace bof3::core {
namespace {

constexpr i32 kPercentMax = 100;
constexpr u32 kHigh15Shift = 15u;
constexpr f64 kInvRetail15 = 1.0 / 32768.0;

} // namespace

GameRand::GameRand(u32 seed, RngPolicy policy) noexcept : m_policy(policy), m_seed(seed), m_xoshiro(seed) {}

void GameRand::Reseed(u32 seed) noexcept {
    m_seed = seed;
    m_xoshiro = ::core::Xoshiro256PlusPlus(seed);
}

u32 GameRand::Next15() noexcept {
    m_seed = (m_seed * kRetailLcgMul) + kRetailLcgInc;
    return (m_seed >> kRetailLcgShift) & kRetailLcgMask;
}

u32 GameRand::NextU32() noexcept {
    if (m_policy == RngPolicy::RetailClassic) {
        const u32 hi = Next15();
        const u32 lo = Next15();
        return (hi << kHigh15Shift) | lo;
    }
    return m_xoshiro.NextU32();
}

u32 GameRand::Range(u32 min_inc, u32 max_inc) noexcept {
    if (max_inc <= min_inc) return min_inc;
    const u32 span = (max_inc - min_inc) + 1u;
    if (m_policy == RngPolicy::RetailClassic) {
        return min_inc + (Next15() % span);
    }
    return static_cast<u32>(m_xoshiro.Range(min_inc, max_inc));
}

bool GameRand::RollPercent(i32 pct) noexcept {
    if (pct <= 0) return false;
    if (pct >= kPercentMax) return true;
    const u32 roll = Range(0u, static_cast<u32>(kPercentMax - 1));
    return std::cmp_less(roll, pct);
}

f64 GameRand::NextUnit() noexcept {
    if (m_policy == RngPolicy::RetailClassic) {
        return static_cast<f64>(Next15()) * kInvRetail15;
    }
    return m_xoshiro.NextF64();
}

GameRandSnapshot GameRand::SaveState() const noexcept {
    return GameRandSnapshot{
        .policy = m_policy,
        .lcg_seed = m_seed,
        .xoshiro_state = m_xoshiro.GetState(),
    };
}

void GameRand::RestoreState(const GameRandSnapshot& snapshot) noexcept {
    m_policy = snapshot.policy;
    m_seed = snapshot.lcg_seed;
    m_xoshiro.SetState(snapshot.xoshiro_state);
}

} // namespace bof3::core
