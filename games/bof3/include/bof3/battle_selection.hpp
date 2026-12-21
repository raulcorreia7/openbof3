#pragma once

#include <bof3/types.hpp>

#include <span>

namespace bof3 {

// Battle/03 participant availability, target cycling and command ordering.
// Every decision reads an explicit snapshot; the transition adapter keeps
// retail storage, masks, UI and messages.
struct BattleSelection {
    static constexpr u8 kNone = 0xFF;
    static constexpr u8 kPartySlots = 3;
    static constexpr u8 kEnemySlots = 8;
    static constexpr u8 kEnemyBase = kPartySlots;
    static constexpr u8 kCombatants = kPartySlots + kEnemySlots;

    static constexpr u16 kStatusParalyzed = 1u << 2;
    static constexpr u16 kStatusConfused = 1u << 5;
    static constexpr u16 kStatusSleeping = 1u << 6;
    static constexpr u16 kStatusPetrified = 1u << 8;
    static constexpr u16 kStatusEgg = 1u << 11;
    static constexpr u16 kStatusKo = 1u << 14;

    static constexpr u16 kPartyCommandBlocked =
        kStatusParalyzed | kStatusConfused | kStatusSleeping | kStatusPetrified | kStatusEgg | kStatusKo;
    static constexpr u16 kEnemyCommandBlocked =
        kStatusParalyzed | kStatusConfused | kStatusSleeping | kStatusPetrified | kStatusKo;
    static constexpr u16 kPartyActBlocked =
        kStatusParalyzed | kStatusSleeping | kStatusPetrified | kStatusEgg | kStatusKo;
    static constexpr u16 kEnemyActBlocked = kStatusParalyzed | kStatusSleeping | kStatusPetrified | kStatusKo;

    static constexpr u32 kActionDragonFormQueued = 1u << 0;
    static constexpr u32 kActionSuppressionExempt = 1u << 4;
    static constexpr u32 kActionCharging = 1u << 14;
    static constexpr u32 kActionPreemptiveTurn = 1u << 15;
    static constexpr u32 kActionDragonFormBerserk = 1u << 16;
    static constexpr u32 kCommandBlockingActions = kActionDragonFormQueued | kActionCharging | kActionDragonFormBerserk;

    static constexpr u8 kSurpriseEnemy = 1;
    static constexpr u8 kSurpriseParty = 2;
    static constexpr u8 kSurpriseBoth = 3;

    struct Combatant {
        bool present{};
        u16 status{};
        u32 action_flags{};
        u16 agility{};
    };

    struct State {
        std::span<const Combatant> party{};
        std::span<const Combatant> enemies{};
        u8 surprise{};
        u8 action_lock{};
        bool preemptive_turn{};
    };

    struct CommandMember {
        u8 member{kNone};
        usize count{};
        u8 member_index{};
        bool finished{};

        friend constexpr bool operator==(const CommandMember&, const CommandMember&) noexcept = default;
    };

    using BlockedFn = bool (*)(const State&, u8) noexcept;
    using TargetFn = u8 (*)(const State&, u8, const BattleSelection&) noexcept;
    using EligibleFn = bool (*)(const State&, u8) noexcept;
    using OrderFn = usize (*)(const State&, std::span<u8>, const BattleSelection&) noexcept;
    using MemberFn = CommandMember (*)(const State&, std::span<const u8>, usize, u8) noexcept;

    [[nodiscard]] static const Combatant* member_at(const State& state, u8 slot) noexcept {
        return static_cast<usize>(slot) < state.party.size() ? &state.party[static_cast<usize>(slot)] : nullptr;
    }

    [[nodiscard]] static const Combatant* enemy_at(const State& state, u8 index) noexcept {
        return static_cast<usize>(index) < state.enemies.size() ? &state.enemies[static_cast<usize>(index)] : nullptr;
    }

    [[nodiscard]] static bool blocked_default(const State& state, u8 slot) noexcept {
        if (slot < kPartySlots) {
            const Combatant* member = member_at(state, slot);
            return !member || !member->present || (member->status & kStatusKo) != 0u;
        }
        const Combatant* enemy = enemy_at(state, static_cast<u8>(slot - kEnemyBase));
        return !enemy || !enemy->present || (enemy->status & kStatusKo) != 0u;
    }

    [[nodiscard]] static u8 target_next_default(const State& state, u8 start, const BattleSelection& rules) noexcept {
        if (!rules.blocked) return kNone;
        if (start < kPartySlots) {
            for (u8 slot = start; slot < kPartySlots; ++slot) {
                if (!rules.blocked(state, slot)) return slot;
            }
            for (u8 slot = 0; slot < start; ++slot) {
                if (!rules.blocked(state, slot)) return slot;
            }
            return kNone;
        }
        if (start < kCombatants) {
            for (u8 slot = start; slot < kCombatants; ++slot) {
                if (!rules.blocked(state, slot)) return slot;
            }
        }
        for (u8 slot = kEnemyBase; slot < start && slot < kCombatants; ++slot) {
            if (!rules.blocked(state, slot)) return slot;
        }
        return kNone;
    }

    [[nodiscard]] static u8 target_prev_default(const State& state, u8 slot, const BattleSelection& rules) noexcept {
        if (!rules.blocked) return kNone;
        if (slot < kPartySlots) {
            for (i8 index = static_cast<i8>(slot); index >= 0; --index) {
                const auto candidate = static_cast<u8>(index);
                if (!rules.blocked(state, candidate)) return candidate;
            }
            const i8 wrap = static_cast<i8>(slot);
            for (i8 index = static_cast<i8>(kPartySlots - 1u); wrap < index; --index) {
                const auto candidate = static_cast<u8>(index);
                if (!rules.blocked(state, candidate)) return candidate;
            }
            return kNone;
        }
        for (i8 index = static_cast<i8>(slot); index >= static_cast<i8>(kEnemyBase); --index) {
            const auto candidate = static_cast<u8>(index);
            if (!rules.blocked(state, candidate)) return candidate;
        }
        const i8 wrap = static_cast<i8>(slot);
        for (i8 index = static_cast<i8>(kCombatants - 1u); wrap < index; --index) {
            const auto candidate = static_cast<u8>(index);
            if (!rules.blocked(state, candidate)) return candidate;
        }
        return kNone;
    }

    [[nodiscard]] static bool can_command_default(const State& state, u8 slot) noexcept {
        if (slot < kPartySlots) {
            const Combatant* member = member_at(state, slot);
            if (!member || !member->present) return false;
            if ((member->status & kPartyCommandBlocked) != 0u) return false;
            if (state.action_lock != 0u && (member->action_flags & kActionSuppressionExempt) == 0u) return false;
            if ((member->action_flags & kCommandBlockingActions) != 0u) return false;
            return state.surprise != kSurpriseParty && state.surprise != kSurpriseBoth;
        }
        const Combatant* enemy = enemy_at(state, static_cast<u8>(slot - kEnemyBase));
        if (!enemy || !enemy->present) return false;
        if ((enemy->status & kEnemyCommandBlocked) != 0u) return false;
        if (state.action_lock != 0u && (enemy->action_flags & kActionSuppressionExempt) == 0u) return false;
        if ((enemy->action_flags & kActionCharging) != 0u) return false;
        return state.surprise != kSurpriseEnemy && state.surprise != kSurpriseBoth;
    }

    [[nodiscard]] static bool can_act_default(const State& state, u8 slot) noexcept {
        if (slot < kPartySlots) {
            const Combatant* member = member_at(state, slot);
            if (!member || !member->present) return false;
            if ((member->status & kPartyActBlocked) != 0u) return false;
            if (state.action_lock != 0u && (member->action_flags & kActionSuppressionExempt) == 0u) return false;
            return state.surprise != kSurpriseParty && state.surprise != kSurpriseBoth;
        }
        const Combatant* enemy = enemy_at(state, static_cast<u8>(slot - kEnemyBase));
        if (!enemy || !enemy->present) return false;
        if ((enemy->status & kEnemyActBlocked) != 0u) return false;
        if (state.action_lock != 0u && (enemy->action_flags & kActionSuppressionExempt) == 0u) return false;
        return state.surprise != kSurpriseEnemy && state.surprise != kSurpriseBoth;
    }

    [[nodiscard]] static usize build_command_order_default(const State& state, std::span<u8> order,
                                                           const BattleSelection& rules) noexcept {
        for (u8& slot : order) slot = kNone;
        if (!rules.can_command) return 0;

        usize count = 0;
        for (usize i = 0; i < state.party.size() && i < order.size(); ++i) {
            const auto slot = static_cast<u8>(i);
            if (slot == kNone) break;
            const Combatant& member = state.party[i];
            if (state.preemptive_turn && (member.action_flags & kActionPreemptiveTurn) == 0u) continue;
            if (!rules.can_command(state, slot)) continue;
            order[count++] = slot;
        }

        for (usize n = 0; n + 1 < count; ++n) {
            for (usize i = n + 1; i < count; ++i) {
                const u8 left = order[n];
                const u8 right = order[i];
                if (state.party[left].agility < state.party[right].agility) {
                    order[n] = right;
                    order[i] = left;
                }
            }
        }

        usize stored = 0;
        for (usize i = 0; i < count; ++i) {
            const u8 slot = order[i];
            if (!rules.can_command(state, slot)) continue;
            order[stored++] = slot;
        }
        for (usize i = stored; i < order.size(); ++i) order[i] = kNone;
        return stored;
    }

    [[nodiscard]] static CommandMember next_command_member_default(const State& state, std::span<const u8> order,
                                                                   usize count, u8 member_index) noexcept {
        usize index = count;
        u8 current = member_index;
        if (index < order.size()) {
            for (; index < order.size(); ++index) {
                const u8 slot = order[index];
                if (slot == kNone) continue;
                current = slot;
                if (static_cast<usize>(slot) >= state.party.size()) continue;
                const Combatant& member = state.party[slot];
                if ((member.status & kStatusConfused) != 0u) continue;
                if ((member.action_flags & kCommandBlockingActions) != 0u) continue;
                return {slot, index, current, false};
            }
        }
        return {kNone, index, current, true};
    }

    BlockedFn blocked{blocked_default};
    TargetFn target_next{target_next_default};
    TargetFn target_prev{target_prev_default};
    EligibleFn can_command{can_command_default};
    EligibleFn can_act{can_act_default};
    OrderFn build_command_order{build_command_order_default};
    MemberFn next_command_member{next_command_member_default};

    [[nodiscard]] bool valid() const noexcept {
        return blocked && target_next && target_prev && can_command && can_act && build_command_order &&
               next_command_member;
    }
};

} // namespace bof3
