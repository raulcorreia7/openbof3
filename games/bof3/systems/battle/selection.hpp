#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <span>

namespace bof3 {

// Battle/03 participant availability, target cycling and command ordering.
// Every decision reads an explicit snapshot; callers retain storage, masks, UI, and messages.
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

        // Some callers reserve trailing placeholders in their party buffer.
        [[nodiscard]] usize EnemyBase() const noexcept {
            usize end = party.size();
            while (end > kPartySlots && !party[end - 1].present) --end;
            return std::max<usize>(kPartySlots, end);
        }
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

    [[nodiscard]] static const Combatant* MemberAt(const State& state, u8 slot) noexcept {
        return slot < state.party.size() ? &state.party[static_cast<usize>(slot)] : nullptr;
    }

    [[nodiscard]] static const Combatant* EnemyAt(const State& state, u8 index) noexcept {
        return index < state.enemies.size() ? &state.enemies[static_cast<usize>(index)] : nullptr;
    }

    [[nodiscard]] static bool BlockedDefault(const State& state, u8 slot) noexcept {
        if (slot < state.EnemyBase()) {
            const Combatant* member = MemberAt(state, slot);
            return !member || !member->present || (member->status & kStatusKo) != 0u;
        }
        const Combatant* enemy = EnemyAt(state, static_cast<u8>(slot - state.EnemyBase()));
        return !enemy || !enemy->present || (enemy->status & kStatusKo) != 0u;
    }

    [[nodiscard]] static u8 Cycle(const State& state, u8 start, const BattleSelection& rules, bool reverse) noexcept {
        if (!rules.blocked) return kNone;
        const usize base = state.EnemyBase();
        const usize first = start < base ? 0u : base;
        const usize end = std::min<usize>(kNone, start < base ? base : base + state.enemies.size());
        if (first >= end) return kNone;
        usize slot = start < end ? start : (reverse ? end - 1 : first);
        for (usize i = first; i < end; ++i) {
            if (!rules.blocked(state, static_cast<u8>(slot))) return static_cast<u8>(slot);
            if (reverse)
                slot = slot == first ? end - 1 : slot - 1;
            else
                slot = slot + 1 == end ? first : slot + 1;
        }
        return kNone;
    }

    [[nodiscard]] static u8 TargetNextDefault(const State& state, u8 start, const BattleSelection& rules) noexcept {
        return Cycle(state, start, rules, false);
    }

    [[nodiscard]] static u8 TargetPrevDefault(const State& state, u8 start, const BattleSelection& rules) noexcept {
        return Cycle(state, start, rules, true);
    }

    [[nodiscard]] static bool CombatantCanCommand(const State& state, const Combatant* combatant, u16 status_mask,
                                                  u32 action_mask, u8 blocked_surprise) noexcept {
        if (!combatant || !combatant->present) return false;
        if ((combatant->status & status_mask) != 0u) return false;
        if (state.action_lock != 0u && (combatant->action_flags & kActionSuppressionExempt) == 0u) return false;
        if ((combatant->action_flags & action_mask) != 0u) return false;
        return state.surprise != blocked_surprise && state.surprise != kSurpriseBoth;
    }

    [[nodiscard]] static bool CanCommandDefault(const State& state, u8 slot) noexcept {
        if (slot < state.EnemyBase()) {
            return CombatantCanCommand(state, MemberAt(state, slot), kPartyCommandBlocked, kCommandBlockingActions,
                                       kSurpriseParty);
        }
        return CombatantCanCommand(state, EnemyAt(state, static_cast<u8>(slot - state.EnemyBase())),
                                   kEnemyCommandBlocked, kActionCharging, kSurpriseEnemy);
    }

    [[nodiscard]] static bool CanActDefault(const State& state, u8 slot) noexcept {
        if (slot < state.EnemyBase()) {
            const Combatant* member = MemberAt(state, slot);
            if (!member || !member->present) return false;
            if ((member->status & kPartyActBlocked) != 0u) return false;
            if (state.action_lock != 0u && (member->action_flags & kActionSuppressionExempt) == 0u) return false;
            return state.surprise != kSurpriseParty && state.surprise != kSurpriseBoth;
        }
        const Combatant* enemy = EnemyAt(state, static_cast<u8>(slot - state.EnemyBase()));
        if (!enemy || !enemy->present) return false;
        if ((enemy->status & kEnemyActBlocked) != 0u) return false;
        if (state.action_lock != 0u && (enemy->action_flags & kActionSuppressionExempt) == 0u) return false;
        return state.surprise != kSurpriseEnemy && state.surprise != kSurpriseBoth;
    }

    [[nodiscard]] static usize BuildCommandOrderDefault(const State& state, std::span<u8> order,
                                                        const BattleSelection& rules) noexcept {
        for (u8& slot : order) slot = kNone;
        if (!rules.can_command) return 0;

        usize count = 0;
        const usize party_limit = std::min<usize>({state.EnemyBase(), state.party.size(), order.size(), kNone});
        for (usize i = 0; i < party_limit; ++i) {
            const auto slot = static_cast<u8>(i);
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

    [[nodiscard]] static CommandMember NextCommandMemberDefault(const State& state, std::span<const u8> order,
                                                                usize count, u8 member_index) noexcept {
        usize index = count;
        u8 current = member_index;
        if (index < order.size()) {
            for (; index < order.size(); ++index) {
                const u8 slot = order[index];
                if (slot == kNone) continue;
                current = slot;
                if (slot >= state.party.size() || !state.party[slot].present) continue;
                const Combatant& member = state.party[slot];
                if ((member.status & kStatusConfused) != 0u) continue;
                if ((member.action_flags & kCommandBlockingActions) != 0u) continue;
                return {slot, index, current, false};
            }
        }
        return {kNone, index, current, true};
    }

    BlockedFn blocked{BlockedDefault};
    TargetFn target_next{TargetNextDefault};
    TargetFn target_prev{TargetPrevDefault};
    EligibleFn can_command{CanCommandDefault};
    EligibleFn can_act{CanActDefault};
    OrderFn build_command_order{BuildCommandOrderDefault};
    MemberFn next_command_member{NextCommandMemberDefault};

    [[nodiscard]] bool Valid() const noexcept {
        return blocked && target_next && target_prev && can_command && can_act && build_command_order &&
               next_command_member;
    }
};

} // namespace bof3
