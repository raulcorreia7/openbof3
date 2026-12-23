#include <engine/sim/ai_tickets.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace sim {
namespace {

inline constexpr usize kDirectorPhaseCount = 3u;
inline constexpr usize kTicketEventKindCount = 5u;

inline constexpr f32 kDirectorRelaxScale = 0.5f;
inline constexpr f32 kDirectorBuildUpScale = 1.0f;
inline constexpr f32 kDirectorPeakScale = 1.25f;

inline constexpr u16 kMeleeBaseCap = 2u;
inline constexpr u16 kMeleeMinCap = 1u;
inline constexpr u16 kMeleeMaxCap = 4u;
inline constexpr f32 kMeleeGlobalCd = 0.25f;
inline constexpr f32 kMeleeEntityCd = 0.75f;
inline constexpr f32 kMeleeTtl = 1.5f;

inline constexpr u16 kRangedBaseCap = 2u;
inline constexpr u16 kRangedMinCap = 1u;
inline constexpr u16 kRangedMaxCap = 3u;
inline constexpr f32 kRangedGlobalCd = 0.35f;
inline constexpr f32 kRangedEntityCd = 1.0f;
inline constexpr f32 kRangedTtl = 2.0f;

inline constexpr u16 kHeavyAoeBaseCap = 1u;
inline constexpr u16 kHeavyAoeMinCap = 1u;
inline constexpr u16 kHeavyAoeMaxCap = 2u;
inline constexpr f32 kHeavyAoeGlobalCd = 1.5f;
inline constexpr f32 kHeavyAoeEntityCd = 4.0f;
inline constexpr f32 kHeavyAoeTtl = 3.0f;

inline constexpr u16 kHealBaseCap = 1u;
inline constexpr u16 kHealMinCap = 1u;
inline constexpr u16 kHealMaxCap = 2u;
inline constexpr f32 kHealGlobalCd = 1.0f;
inline constexpr f32 kHealEntityCd = 3.0f;
inline constexpr f32 kHealTtl = 2.5f;

inline constexpr u16 kDebuffBaseCap = 1u;
inline constexpr u16 kDebuffMinCap = 1u;
inline constexpr u16 kDebuffMaxCap = 2u;
inline constexpr f32 kDebuffGlobalCd = 0.75f;
inline constexpr f32 kDebuffEntityCd = 2.5f;
inline constexpr f32 kDebuffTtl = 2.0f;

inline constexpr u16 kFlankBaseCap = 3u;
inline constexpr u16 kFlankMinCap = 1u;
inline constexpr u16 kFlankMaxCap = 5u;
inline constexpr f32 kFlankGlobalCd = 0.1f;
inline constexpr f32 kFlankEntityCd = 0.5f;
inline constexpr f32 kFlankTtl = 2.5f;

inline constexpr u16 kBossSigBaseCap = 1u;
inline constexpr u16 kBossSigMinCap = 1u;
inline constexpr u16 kBossSigMaxCap = 1u;
inline constexpr f32 kBossSigGlobalCd = 2.0f;
inline constexpr f32 kBossSigEntityCd = 5.0f;
inline constexpr f32 kBossSigTtl = 4.0f;

[[nodiscard]] f32 PhaseScale(DirectorPhase phase) noexcept {
    switch (phase) {
    case DirectorPhase::Relax:
        return kDirectorRelaxScale;
    case DirectorPhase::BuildUp:
        return kDirectorBuildUpScale;
    case DirectorPhase::Peak:
        return kDirectorPeakScale;
    }
    return kDirectorBuildUpScale;
}

[[nodiscard]] f32 LerpF32(f32 a, f32 b, f32 t) noexcept {
    return a + ((b - a) * t);
}

} // namespace

StrView BuiltinPoolName(BuiltinTicketPool pool) noexcept {
    constexpr std::array<StrView, kBuiltinTicketPoolCount> kNames = {
        "MeleeAttack", "RangedAttack", "HeavyAoE", "HealSupport", "DebuffControl", "FlankMove", "BossSignature",
    };
    const auto idx = static_cast<usize>(pool);
    return idx < kNames.size() ? kNames[idx] : StrView{"Unknown"};
}

TicketPoolId BuiltinPoolId(BuiltinTicketPool pool) noexcept {
    return TicketPoolId{BuiltinPoolName(pool)};
}

Opt<BuiltinTicketPool> ParseBuiltinPool(StrView name) noexcept {
    for (usize i = 0u; i < kBuiltinTicketPoolCount; ++i) {
        const auto pool = static_cast<BuiltinTicketPool>(i);
        if (BuiltinPoolName(pool) == name) return pool;
    }
    return std::nullopt;
}

StrView DirectorPhaseName(DirectorPhase phase) noexcept {
    constexpr std::array<StrView, kDirectorPhaseCount> kNames = {"BuildUp", "Peak", "Relax"};
    const auto idx = static_cast<usize>(phase);
    return idx < kNames.size() ? kNames[idx] : StrView{"Unknown"};
}

StrView TicketEventKindName(TicketEventKind kind) noexcept {
    constexpr std::array<StrView, kTicketEventKindCount> kNames = {
        "Awarded", "Released", "Expired", "Revoked", "Preempted",
    };
    const auto idx = static_cast<usize>(kind);
    return idx < kNames.size() ? kNames[idx] : StrView{"Unknown"};
}

TicketPoolConfig DefaultPoolConfig(BuiltinTicketPool pool) noexcept {
    const TicketPoolId id = BuiltinPoolId(pool);
    switch (pool) {
    case BuiltinTicketPool::MeleeAttack:
        return {id, kMeleeBaseCap, kMeleeMinCap, kMeleeMaxCap, kMeleeGlobalCd, kMeleeEntityCd, kMeleeTtl, true};
    case BuiltinTicketPool::RangedAttack:
        return {id, kRangedBaseCap, kRangedMinCap, kRangedMaxCap, kRangedGlobalCd, kRangedEntityCd, kRangedTtl, true};
    case BuiltinTicketPool::HeavyAoE:
        return {
            id,  kHeavyAoeBaseCap, kHeavyAoeMinCap, kHeavyAoeMaxCap, kHeavyAoeGlobalCd, kHeavyAoeEntityCd, kHeavyAoeTtl,
            true};
    case BuiltinTicketPool::HealSupport:
        return {id, kHealBaseCap, kHealMinCap, kHealMaxCap, kHealGlobalCd, kHealEntityCd, kHealTtl, true};
    case BuiltinTicketPool::DebuffControl:
        return {id, kDebuffBaseCap, kDebuffMinCap, kDebuffMaxCap, kDebuffGlobalCd, kDebuffEntityCd, kDebuffTtl, true};
    case BuiltinTicketPool::FlankMove:
        return {id, kFlankBaseCap, kFlankMinCap, kFlankMaxCap, kFlankGlobalCd, kFlankEntityCd, kFlankTtl, true};
    case BuiltinTicketPool::BossSignature:
        return {id,   kBossSigBaseCap, kBossSigMinCap, kBossSigMaxCap, kBossSigGlobalCd, kBossSigEntityCd, kBossSigTtl,
                false};
    }
    return TicketPoolConfig{.pool_id = id};
}

u16 ScalePoolCapacity(const TicketPoolConfig& cfg, const DirectorIntensity& director) noexcept {
    const u16 lo = std::min(cfg.min_capacity, cfg.max_capacity);
    const u16 hi = std::max(cfg.min_capacity, cfg.max_capacity);
    const u16 base = std::clamp(cfg.base_capacity, lo, hi);
    const f32 intensity = std::clamp(director.intensity, kMinDirectorIntensity, kMaxDirectorIntensity);
    const f32 pressure = std::clamp(director.pressure, kMinDirectorIntensity, kMaxDirectorIntensity);
    const f32 combined =
        std::clamp(intensity * pressure * PhaseScale(director.phase), kMinDirectorIntensity, kMaxDirectorIntensity);
    const f32 scaled =
        combined <= kDefaultDirectorIntensity
            ? LerpF32(static_cast<f32>(lo), static_cast<f32>(base), combined)
            : LerpF32(static_cast<f32>(base), static_cast<f32>(hi), combined - kDefaultDirectorIntensity);
    const auto rounded = static_cast<i64>(std::lround(scaled));
    return static_cast<u16>(std::clamp<i64>(rounded, static_cast<i64>(lo), static_cast<i64>(hi)));
}

} // namespace sim
