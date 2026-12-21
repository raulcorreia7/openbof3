#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Battle/03 turn HP and AP application: party and enemy HP-change handlers
// plus command AP payment. Every decision receives explicit combatant values;
// the transition bridge keeps field-width narrowing, sound/effect calls and
// hooks in the pinned order.
struct BattleTurnVitals {
    static constexpr u16 kStatusKo = 1u << 14u;
    static constexpr u8 kHitHp = 1u << 0u;
    static constexpr u8 kHitAp = 1u << 1u;
    static constexpr u8 kCommandExamine = 0u;
    static constexpr u8 kCommandAbility = 4u;

    enum class Cue : u8 {
        None,
        PartyDamage,
        PartyKo,
        PartyHeal,
        EnemyHeal,
    };

    struct HpInput {
        i64 hp{};
        i64 max_hp{};
        i64 change{};
        u16 status{};
        u8 target_flags{};
    };

    struct HpResult {
        // Survivor HP before the target field's width conversion and max cap.
        i64 remaining{};
        u16 status{};
        Cue cue{};
        bool lethal{};
        bool queue_hp{};
        bool queue_ap{};

        friend constexpr bool operator==(const HpResult&, const HpResult&) noexcept = default;
    };

    struct CommandInput {
        i64 ap{};
        i64 cost{};
        u8 command_type{};
    };

    struct CommandResult {
        i64 ap{};
        u8 command_type{};
        bool paid{};
        bool deducted{};

        friend constexpr bool operator==(const CommandResult&, const CommandResult&) noexcept = default;
    };

    // A lethal delta replaces the whole status word with KO, matching the
    // retail store. Otherwise the signed change heals below zero and the
    // original status survives untouched.
    [[nodiscard]] static constexpr HpResult apply_party_hp_default(const HpInput& in) noexcept {
        const bool queue_hp = (in.target_flags & kHitHp) != 0u;
        const bool queue_ap = (in.target_flags & kHitAp) != 0u;
        if (in.hp <= in.change) {
            return {0, kStatusKo, Cue::PartyKo, true, queue_hp, queue_ap};
        }
        const Cue cue = in.change < 0 ? Cue::PartyHeal : Cue::PartyDamage;
        return {in.hp - in.change, in.status, cue, false, queue_hp, queue_ap};
    }

    [[nodiscard]] static constexpr HpResult apply_enemy_hp_default(const HpInput& in) noexcept {
        const bool queue_hp = (in.target_flags & kHitHp) != 0u;
        if (in.hp <= in.change) {
            return {0, kStatusKo, Cue::None, true, queue_hp, false};
        }
        return {in.hp - in.change, in.status, in.change < 0 ? Cue::EnemyHeal : Cue::None, false, queue_hp, false};
    }

    [[nodiscard]] static constexpr i64 cap_hp_default(i64 candidate, i64 max_hp) noexcept {
        return max_hp < candidate ? max_hp : candidate;
    }

    [[nodiscard]] static constexpr CommandResult pay_command_default(const CommandInput& in) noexcept {
        const bool ability = in.command_type == kCommandAbility;
        return {ability ? in.ap - in.cost : in.ap, kCommandExamine, true, ability};
    }

    using HpFn = HpResult (*)(const HpInput&) noexcept;
    using CapFn = i64 (*)(i64, i64) noexcept;
    using CommandFn = CommandResult (*)(const CommandInput&) noexcept;

    HpFn apply_party_hp{apply_party_hp_default};
    HpFn apply_enemy_hp{apply_enemy_hp_default};
    CapFn cap_hp{cap_hp_default};
    CommandFn pay_command{pay_command_default};

    [[nodiscard]] bool valid() const noexcept { return apply_party_hp && apply_enemy_hp && cap_hp && pay_command; }
};

} // namespace bof3
