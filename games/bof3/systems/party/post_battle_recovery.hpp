#pragma once

// Clean-room post-battle recovery (Cleanse, Revive, Full) clearing all negative
// statuses, fatigue penalties, stale derived max_hp, low_hp flags, and willpower
// across both active and benched joined party members. Defeat and Off are untouched.

#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>

namespace bof3::party {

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

[[nodiscard]] inline bool ClearLowHpIfRecovered(i64 hp, i64 max_hp, u32& status_mask) noexcept {
    if (max_hp > 0 && hp > (max_hp / kLowHpThresholdDivisor) && (status_mask & kStatusLowHp) != 0u) {
        status_mask &= ~kStatusLowHp;
        return true;
    }
    return false;
}

inline bool ApplyRecoveryToCharacter(Character& member, RecoveryMode mode) {
    if (mode == RecoveryMode::Off || !member.condition.joined) return false;

    // Clear fatigue and all negative status/ailment/debuff bits (even on KO'd members).
    using ::core::literals::operator""_id;
    member.condition.fatigue = 0;
    member.condition.status_mask &= ~kAllNegativeStatusMask;
    member.ailments.mask = 0u;
    member.ailments.turns.fill(0u);
    (void)DetachModifiersBySource(member, "debuff.fatigue"_id);
    ResolveStats(member.base, member.modifiers, member.stats, &member.vitals, &member.dirty_stats);

    const i64 max_hp = member.stats.max_hp;
    const i64 max_ap = member.stats.max_ap;

    if (mode == RecoveryMode::Cleanse) {
        (void)ClearLowHpIfRecovered(member.vitals.hp, max_hp, member.condition.status_mask);
        return true;
    }

    if (mode == RecoveryMode::Revive) {
        if (member.vitals.hp <= 0 || (member.condition.status_mask & kStatusKo) != 0u) {
            member.vitals.hp = 1;
            member.condition.status_mask &= ~kStatusKo;
            member.condition.willpower = member.condition.max_willpower;
        }
        (void)ClearLowHpIfRecovered(member.vitals.hp, max_hp, member.condition.status_mask);
        return true;
    }

    // Full / Second Wind recovery.
    member.condition.status_mask = kStatusNone;
    member.condition.willpower = member.condition.max_willpower;
    member.vitals.hp = max_hp;
    member.vitals.ap = max_ap;
    return true;
}

inline bool ApplyRecoveryToCharacter(PartyRoster& roster, CharacterId member, RecoveryMode mode) {
    auto* c = roster.Find(member);
    return c != nullptr ? ApplyRecoveryToCharacter(*c, mode) : false;
}

inline usize ApplyPostBattleRecovery(PartyRoster& roster, RecoveryMode mode, BattleOutcome outcome) {
    if (mode == RecoveryMode::Off || outcome == BattleOutcome::Defeat) return 0u;
    usize recovered = 0u;
    const auto try_recover = [&](CharacterId id) {
        if (ApplyRecoveryToCharacter(roster, id, mode)) ++recovered;
    };
    for (const CharacterId id : roster.active_members) try_recover(id);
    for (const CharacterId id : roster.reserve_members) try_recover(id);
    return recovered;
}

} // namespace bof3::party
