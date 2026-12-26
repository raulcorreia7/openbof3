#pragma once

// Clean-room post-battle recovery (Cleanse, Revive, Full) clearing all negative
// statuses, fatigue penalties, stale derived max_hp, low_hp flags, and willpower
// across both active and benched joined party members. Defeat and Off are untouched.

#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/sim/entity_store.hpp>

namespace bof3::party {

inline constexpr u32 kStatusNone = 0u;
inline constexpr u32 kStatusKo = 1u << 0u;
inline constexpr u32 kStatusLowHp = 1u << 1u;
inline constexpr u32 kStatusAilmentMask = 0x0FFCu;
inline constexpr u32 kStatusPenaltyDrain = 1u << 12u;
inline constexpr u32 kStatusPenaltyDebuff = 1u << 13u;
inline constexpr u32 kAllNegativeStatusMask = kStatusAilmentMask | kStatusPenaltyDrain | kStatusPenaltyDebuff;
inline constexpr i64 kLowHpThresholdDivisor = 4;

enum class RecoveryMode : u8 {
    Off = 0,
    Cleanse,
    Revive,
    Full,
};

enum class BattleOutcome : u8 {
    Victory = 0,
    Defeat,
    ReturnToArea,
};

struct PartyCondition {
    u32 status_mask = kStatusNone;
    i32 fatigue = 0;
    i64 willpower = 0;
    i64 max_willpower = 0;
    bool joined = true;
};

[[nodiscard]] inline bool ClearLowHpIfRecovered(i64 hp, i64 max_hp, u32& status_mask) noexcept {
    if (max_hp > 0 && hp > (max_hp / kLowHpThresholdDivisor) && (status_mask & kStatusLowHp) != 0u) {
        status_mask &= ~kStatusLowHp;
        return true;
    }
    return false;
}

inline bool ApplyRecoveryToEntity(sim::EntityStore& reg, sim::Entity entity, RecoveryMode mode) {
    if (mode == RecoveryMode::Off || entity == sim::kNullEntity || !reg.valid(entity)) return false;
    auto* cond = reg.try_get<PartyCondition>(entity);
    auto* vitals = reg.try_get<Vitals>(entity);
    if (cond == nullptr || !cond->joined || vitals == nullptr) return false;

    // Clear fatigue and all negative status/ailment/debuff bits (even on KO'd members).
    using ::core::literals::operator""_id;
    cond->fatigue = 0;
    cond->status_mask &= ~kAllNegativeStatusMask;
    DetachModifiersBySource(reg, entity, "debuff.fatigue"_id);
    MarkStatsDirty(reg, entity);
    (void)ResolveDirtyStats(reg);

    const auto* resolved = reg.try_get<ResolvedAttributes>(entity);
    const i64 max_hp = resolved != nullptr ? resolved->max_hp : vitals->hp;
    const i64 max_ap = resolved != nullptr ? resolved->max_ap : vitals->ap;

    if (mode == RecoveryMode::Cleanse) {
        (void)ClearLowHpIfRecovered(vitals->hp, max_hp, cond->status_mask);
        return true;
    }

    if (mode == RecoveryMode::Revive) {
        if (vitals->hp <= 0 || (cond->status_mask & kStatusKo) != 0u) {
            vitals->hp = 1;
            cond->status_mask &= ~kStatusKo;
            cond->willpower = cond->max_willpower;
        }
        (void)ClearLowHpIfRecovered(vitals->hp, max_hp, cond->status_mask);
        return true;
    }

    // Full / Second Wind recovery.
    cond->status_mask = kStatusNone;
    cond->willpower = cond->max_willpower;
    vitals->hp = max_hp;
    vitals->ap = max_ap;
    return true;
}

inline usize ApplyPostBattleRecovery(sim::EntityStore& reg, const PartyRoster& roster, RecoveryMode mode,
                                     BattleOutcome outcome) {
    if (mode == RecoveryMode::Off || outcome == BattleOutcome::Defeat) return 0u;
    usize recovered = 0u;
    const auto try_recover = [&](sim::Entity e) {
        if (ApplyRecoveryToEntity(reg, e, mode)) ++recovered;
    };
    for (const sim::Entity e : roster.active_members) try_recover(e);
    for (const sim::Entity e : roster.reserve_members) try_recover(e);
    return recovered;
}

} // namespace bof3::party
