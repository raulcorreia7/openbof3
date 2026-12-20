#pragma once

#include <cstdint>

namespace bof3 {

// Battle/03 round-end sleep/confusion recovery, poison follow-ups and turn
// regeneration. Every decision takes explicit battler values so a world can
// replace a rule without sharing mutable battle state.
struct RoundEnd {
    static constexpr std::uint16_t kStatusUnknown0 = 1u << 0;
    static constexpr std::uint16_t kStatusConfused = 1u << 5;
    static constexpr std::uint16_t kStatusSleeping = 1u << 6;
    static constexpr std::uint16_t kStatusPoisoned = 1u << 7;

    static constexpr std::uint8_t kHitHp = 1u << 0;
    static constexpr std::uint8_t kHitAp = 1u << 1;
    static constexpr std::uint8_t kHitHpLanded = 1u << 4;
    static constexpr std::uint8_t kHitApLanded = 1u << 5;

    static constexpr std::uint8_t kFollowUpMode = 6u;
    static constexpr std::uint8_t kFollowUpStep = 5u;
    static constexpr std::uint8_t kFormationPenalty = 5u;
    static constexpr std::uint8_t kCharacterRyuYoung = 0u;
    static constexpr std::uint8_t kCharacterPeco = 6u;
    static constexpr std::uint8_t kCharacterRyuAdult = 7u;
    static constexpr std::uint8_t kBattleDragonFormDrain = 0x12u;
    static constexpr std::uint8_t kWeaponBeastSpear = 82u;
    static constexpr std::uint8_t kArmorLifeArmor = 31u;
    static constexpr std::uint8_t kAccessoryCupidsLyre = 22u;
    static constexpr std::uint8_t kAccessoryIvoryCharm = 23u;

    struct Recovery {
        std::uint16_t status{};
        std::uint8_t counter{};
        bool recovered{};
    };

    struct Message {
        unsigned event_id{};
        bool single{};
    };

    struct FollowUp {
        std::uint8_t mode{};
        std::uint8_t step{};
        std::uint8_t pick{};
        std::uint8_t sub_step{};
        std::uint8_t target_flags{};
    };

    struct TurnDamage {
        std::int64_t hp_change{};
        std::int64_t ap_change{};

        friend constexpr bool operator==(const TurnDamage&, const TurnDamage&) noexcept = default;
    };

    struct PartyTurnInput {
        std::uint64_t formation{};
        std::uint64_t character_id{};
        bool dragon_form{};
        std::uint64_t battle_dragon_form{};
        std::uint64_t weapon{};
        std::uint64_t armor{};
        std::uint64_t accessory_first{};
        std::uint64_t accessory_second{};
        std::uint16_t status{};
        std::int64_t hp{};
        std::int64_t max_hp{};
    };

    struct EnemyTurnInput {
        std::uint16_t status{};
        std::int64_t max_hp{};
    };

    using StatusAppliesFn = bool (*)(bool, std::uint16_t, std::uint16_t) noexcept;
    using RecoverStatusFn = Recovery (*)(std::uint16_t, std::uint8_t, std::uint16_t, bool) noexcept;
    using RecoveryMessageFn = Message (*)(unsigned, unsigned, unsigned) noexcept;
    using PoisonFollowUpFn = FollowUp (*)() noexcept;
    using PartyTurnFn = TurnDamage (*)(const PartyTurnInput&) noexcept;
    using EnemyTurnFn = TurnDamage (*)(const EnemyTurnInput&) noexcept;
    using TurnActiveFn = bool (*)(std::int64_t, std::int64_t) noexcept;
    using TurnFollowUpFn = FollowUp (*)(std::int64_t, std::int64_t) noexcept;

    [[nodiscard]] static constexpr std::int64_t party_drain(std::int64_t max_hp) noexcept {
        if (max_hp <= 0) return 0;
        return max_hp / 20 + (max_hp % 20 >= 10);
    }

    [[nodiscard]] static constexpr bool status_applies_default(bool unlocked, std::uint16_t status,
                                                               std::uint16_t mask) noexcept {
        return unlocked && (status & mask) != 0u;
    }

    [[nodiscard]] static constexpr Recovery recover_status_default(std::uint16_t status, std::uint8_t counter,
                                                                   std::uint16_t mask, bool recovered) noexcept {
        if (recovered) {
            return {static_cast<std::uint16_t>(status & static_cast<std::uint16_t>(~mask)), 0u, true};
        }
        return {status, static_cast<std::uint8_t>(counter + 1u), false};
    }

    [[nodiscard]] static constexpr Message recovery_message_default(unsigned count, unsigned multi,
                                                                    unsigned single) noexcept {
        if (count == 1u) return {single, true};
        return {multi, false};
    }

    [[nodiscard]] static constexpr FollowUp poison_followup_default() noexcept {
        return {kFollowUpMode, kFollowUpStep, 0u, 0u, static_cast<std::uint8_t>(kHitHp | kHitHpLanded)};
    }

    [[nodiscard]] static constexpr TurnDamage party_turn_default(const PartyTurnInput& in) noexcept {
        const auto drain = party_drain(in.max_hp);
        const bool dragon = (in.character_id == kCharacterRyuYoung || in.character_id == kCharacterRyuAdult) &&
                            in.dragon_form && in.battle_dragon_form == kBattleDragonFormDrain;
        const auto regenerates = [](std::uint64_t accessory) noexcept {
            return accessory == kAccessoryCupidsLyre || accessory == kAccessoryIvoryCharm;
        };
        std::int64_t change = in.formation == kFormationPenalty ? -1 : 0;
        if (in.character_id == kCharacterPeco || dragon) change -= drain;
        if (in.weapon == kWeaponBeastSpear) {
            change += drain;
            if (change >= in.hp) change = in.hp > 0 ? in.hp - 1 : -1;
        }
        if (in.armor == kArmorLifeArmor) --change;
        if (regenerates(in.accessory_first)) --change;
        if (regenerates(in.accessory_second)) --change;
        if ((in.status & kStatusUnknown0) && in.max_hp > 0) change -= in.max_hp / 2;
        return {change, 0};
    }

    [[nodiscard]] static constexpr TurnDamage enemy_turn_default(const EnemyTurnInput& in) noexcept {
        if ((in.status & kStatusUnknown0) && in.max_hp > 0) return {-(in.max_hp / 2), 0};
        return {};
    }

    [[nodiscard]] static constexpr bool turn_active_default(std::int64_t hp_change, std::int64_t ap_change) noexcept {
        return hp_change != 0 || ap_change != 0;
    }

    [[nodiscard]] static constexpr FollowUp turn_followup_default(std::int64_t hp_change,
                                                                  std::int64_t ap_change) noexcept {
        std::uint8_t flags = 0;
        if (hp_change != 0) flags = static_cast<std::uint8_t>(flags | (kHitHp | kHitHpLanded));
        if (ap_change != 0) flags = static_cast<std::uint8_t>(flags | (kHitAp | kHitApLanded));
        return {kFollowUpMode, kFollowUpStep, 0u, 0u, flags};
    }

    StatusAppliesFn status_applies{status_applies_default};
    RecoverStatusFn recover_status{recover_status_default};
    RecoveryMessageFn recovery_message{recovery_message_default};
    PoisonFollowUpFn poison_followup{poison_followup_default};
    PartyTurnFn party_turn{party_turn_default};
    EnemyTurnFn enemy_turn{enemy_turn_default};
    TurnActiveFn turn_active{turn_active_default};
    TurnFollowUpFn turn_followup{turn_followup_default};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return status_applies && recover_status && recovery_message && poison_followup && party_turn && enemy_turn &&
               turn_active && turn_followup;
    }
};

} // namespace bof3
