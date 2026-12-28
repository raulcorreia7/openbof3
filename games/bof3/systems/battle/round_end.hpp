#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Battle/03 round-end sleep/confusion recovery, poison follow-ups and turn
// regeneration. Every decision takes explicit battler values so a world can
// replace a rule without sharing mutable battle state.
struct RoundEnd {
    static constexpr u16 kStatusUnknown0 = 1u << 0;
    static constexpr u16 kStatusSilenced = 1u << 4;
    static constexpr u16 kStatusConfused = 1u << 5;
    static constexpr u16 kStatusSleeping = 1u << 6;
    static constexpr u16 kStatusPoisoned = 1u << 7;
    static constexpr u16 kStatusEgg = 1u << 11;
    static constexpr u16 kAutoRecoverMask = static_cast<u16>(kStatusConfused | kStatusSleeping);
    static constexpr u8 kEggHatchTurns = 5u;
    static constexpr u8 kChargeKoTurns = 3u;
    static constexpr u16 kEggCureMask = 0x8FFu;

    static constexpr u8 kHitHp = 1u << 0;
    static constexpr u8 kHitAp = 1u << 1;
    static constexpr u8 kHitHpLanded = 1u << 4;
    static constexpr u8 kHitApLanded = 1u << 5;

    static constexpr u8 kFollowUpMode = 6u;
    static constexpr u8 kFollowUpStep = 5u;
    static constexpr u8 kFormationPenalty = 5u;
    static constexpr u8 kCharacterRyuYoung = 0u;
    static constexpr u8 kCharacterPeco = 6u;
    static constexpr u8 kCharacterRyuAdult = 7u;
    static constexpr u8 kBattleDragonFormDrain = 0x12u;
    static constexpr u8 kWeaponBeastSpear = 82u;
    static constexpr u8 kArmorLifeArmor = 31u;
    static constexpr u8 kAccessoryCupidsLyre = 22u;
    static constexpr u8 kAccessoryIvoryCharm = 23u;
    static constexpr i64 kDrainDivisor = 20;
    static constexpr i64 kDrainRoundThreshold = 10;

    struct Recovery {
        u16 status{};
        u8 counter{};
        bool recovered{};
    };

    struct Message {
        u32 event_id{};
        bool single{};
    };

    struct FollowUp {
        u8 mode{};
        u8 step{};
        u8 pick{};
        u8 sub_step{};
        u8 target_flags{};
    };

    struct TurnDamage {
        i64 hp_change{};
        i64 ap_change{};

        friend constexpr bool operator==(const TurnDamage&, const TurnDamage&) noexcept = default;
    };

    struct DragonUpkeepOrderOutcome {
        bool upkeep_ran_first{};
        bool dragon_reverted{};
        i64 ap_after{};

        friend constexpr bool operator==(const DragonUpkeepOrderOutcome&,
                                         const DragonUpkeepOrderOutcome&) noexcept = default;
    };

    // Retail Battle_RunRoundEnd runs turn regen BEFORE dragon AP upkeep (fix_dragon_upkeep_order=false),
    // allowing AP regen to mask a dragon revert. Setting fix_dragon_upkeep_order=true runs dragon AP
    // upkeep first so insufficient AP reverts the dragon before turn regen restores AP.
    [[nodiscard]] static constexpr DragonUpkeepOrderOutcome
    StepDragonUpkeepAndRegen(i64 current_ap, i64 max_ap, i64 upkeep_cost, i64 ap_regen,
                             bool fix_dragon_upkeep_order) noexcept {
        const i64 cap = max_ap > 0 ? max_ap : current_ap + (ap_regen > 0 ? ap_regen : 0);
        const i64 cost = upkeep_cost > 0 ? upkeep_cost : 0;
        auto clamp_ap = [cap](i64 v) noexcept -> i64 {
            if (v < 0) return 0;
            return v > cap ? cap : v;
        };
        if (fix_dragon_upkeep_order) {
            if (current_ap < cost) {
                return {.upkeep_ran_first = true, .dragon_reverted = true, .ap_after = clamp_ap(current_ap + ap_regen)};
            }
            return {
                .upkeep_ran_first = true, .dragon_reverted = false, .ap_after = clamp_ap(current_ap - cost + ap_regen)};
        }
        const i64 after_regen = clamp_ap(current_ap + ap_regen);
        if (after_regen < cost) {
            return {.upkeep_ran_first = false, .dragon_reverted = true, .ap_after = after_regen};
        }
        return {.upkeep_ran_first = false, .dragon_reverted = false, .ap_after = clamp_ap(after_regen - cost)};
    }

    struct PartyTurnInput {
        u64 formation{};
        u64 character_id{};
        bool dragon_form{};
        u64 battle_dragon_form{};
        u64 weapon{};
        u64 armor{};
        u64 accessory_first{};
        u64 accessory_second{};
        u16 status{};
        i64 hp{};
        i64 max_hp{};
    };

    struct EnemyTurnInput {
        u16 status{};
        i64 max_hp{};
    };

    using StatusAppliesFn = bool (*)(bool, u16, u16) noexcept;
    using RecoverStatusFn = Recovery (*)(u16, u8, u16, bool) noexcept;
    using RecoveryMessageFn = Message (*)(u32, u32, u32) noexcept;
    using PoisonFollowUpFn = FollowUp (*)() noexcept;
    using PartyTurnFn = TurnDamage (*)(const PartyTurnInput&) noexcept;
    using EnemyTurnFn = TurnDamage (*)(const EnemyTurnInput&) noexcept;
    using TurnActiveFn = bool (*)(i64, i64) noexcept;
    using TurnFollowUpFn = FollowUp (*)(i64, i64) noexcept;

    [[nodiscard]] static constexpr i64 PartyDrain(i64 max_hp) noexcept {
        if (max_hp <= 0) return 0;
        return max_hp / kDrainDivisor + (max_hp % kDrainDivisor >= kDrainRoundThreshold);
    }

    [[nodiscard]] static constexpr bool StatusAppliesDefault(bool unlocked, u16 status, u16 mask) noexcept {
        return unlocked && (status & mask) != 0u;
    }

    [[nodiscard]] static constexpr Recovery RecoverStatusDefault(u16 status, u8 counter, u16 mask,
                                                                 bool recovered) noexcept {
        if (recovered) {
            return {static_cast<u16>(status & static_cast<u16>(~mask)), 0u, true};
        }
        return {status, static_cast<u8>(counter + 1u), false};
    }

    [[nodiscard]] static constexpr Message RecoveryMessageDefault(u32 count, u32 multi, u32 single) noexcept {
        if (count == 1u) return {single, true};
        return {multi, false};
    }

    [[nodiscard]] static constexpr FollowUp PoisonFollowupDefault() noexcept {
        return {kFollowUpMode, kFollowUpStep, 0u, 0u, static_cast<u8>(kHitHp | kHitHpLanded)};
    }

    [[nodiscard]] static constexpr bool Regenerates(u64 accessory) noexcept {
        return accessory == kAccessoryCupidsLyre || accessory == kAccessoryIvoryCharm;
    }

    [[nodiscard]] static constexpr bool IsDrainingDragon(const PartyTurnInput& in) noexcept {
        const bool is_ryu = in.character_id == kCharacterRyuYoung || in.character_id == kCharacterRyuAdult;
        return is_ryu && in.dragon_form && in.battle_dragon_form == kBattleDragonFormDrain;
    }

    [[nodiscard]] static constexpr TurnDamage PartyTurnDefault(const PartyTurnInput& in) noexcept {
        const auto drain = PartyDrain(in.max_hp);
        i64 change = in.formation == kFormationPenalty ? -1 : 0;
        if (in.character_id == kCharacterPeco || IsDrainingDragon(in)) change -= drain;
        if (in.weapon == kWeaponBeastSpear) {
            change += drain;
            if (change >= in.hp) change = in.hp > 0 ? in.hp - 1 : -1;
        }
        if (in.armor == kArmorLifeArmor) --change;
        if (Regenerates(in.accessory_first)) --change;
        if (Regenerates(in.accessory_second)) --change;
        if ((in.status & kStatusUnknown0) && in.max_hp > 0) change -= in.max_hp / 2;
        return {change, 0};
    }

    [[nodiscard]] static constexpr TurnDamage EnemyTurnDefault(const EnemyTurnInput& in) noexcept {
        if ((in.status & kStatusUnknown0) && in.max_hp > 0) return {-(in.max_hp / 2), 0};
        return {};
    }

    [[nodiscard]] static constexpr bool TurnActiveDefault(i64 hp_change, i64 ap_change) noexcept {
        return hp_change != 0 || ap_change != 0;
    }

    [[nodiscard]] static constexpr FollowUp TurnFollowupDefault(i64 hp_change, i64 ap_change) noexcept {
        u8 flags = 0;
        if (hp_change != 0) flags = static_cast<u8>(flags | (kHitHp | kHitHpLanded));
        if (ap_change != 0) flags = static_cast<u8>(flags | (kHitAp | kHitApLanded));
        return {kFollowUpMode, kFollowUpStep, 0u, 0u, flags};
    }

    StatusAppliesFn status_applies{StatusAppliesDefault};
    RecoverStatusFn recover_status{RecoverStatusDefault};
    RecoveryMessageFn recovery_message{RecoveryMessageDefault};
    PoisonFollowUpFn poison_followup{PoisonFollowupDefault};
    PartyTurnFn party_turn{PartyTurnDefault};
    EnemyTurnFn enemy_turn{EnemyTurnDefault};
    TurnActiveFn turn_active{TurnActiveDefault};
    TurnFollowUpFn turn_followup{TurnFollowupDefault};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return status_applies && recover_status && recovery_message && poison_followup && party_turn && enemy_turn &&
               turn_active && turn_followup;
    }
};

} // namespace bof3
