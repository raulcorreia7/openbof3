#pragma once

#include <bof3/assets/schema/types.hpp>

#include <optional>
#include <span>
#include <utility>

namespace bof3 {

// Battle/03 turn queue rules: cancel one queued battler, insert at the front,
// queue party attack commands and decide party reprisals. Every operation
// receives explicit state; adapters retain retail storage, masks and hooks.
struct TurnQueue {
    using Index = usize;

    static constexpr Index kCommandExamine = 0;
    static constexpr Index kCommandAttack = 1;
    static constexpr Index kActionAbility = 4;
    static constexpr Index kTimedBlow = 161;

    // Empty queue slots are std::nullopt here. A provider or typed adapter
    // maps its own sentinel to and from this representation.
    struct Slots {
        usize count{};
        void* context{};
        std::optional<Index> (*read)(const void*, usize) noexcept = nullptr;
        void (*write)(void*, usize, std::optional<Index>) noexcept = nullptr;

        [[nodiscard]] static constexpr Slots Over(std::span<std::optional<Index>> values) noexcept {
            return {values.size(), values.data(), &ReadOptional, &WriteOptional};
        }

    private:
        [[nodiscard]] static std::optional<Index> ReadOptional(const void* context, usize index) noexcept {
            return static_cast<const std::optional<Index>*>(context)[index];
        }

        static void WriteOptional(void* context, usize index, std::optional<Index> value) noexcept {
            static_cast<std::optional<Index>*>(context)[index] = value;
        }
    };

    struct CancelState {
        bool player{};
        Index command_type{};
        bool defending{};
        bool ability_alt_pose{};
    };

    struct CancelResult {
        Index command_type{};
        bool clear_defending{};
        bool clear_ability_alt_pose{};
    };

    struct InsertResult {
        Index cursor{};
        bool stored{};
    };

    struct AttackQueueState {
        Index command_count{};
        Slots command_order{};
        Index party_count{};
    };

    struct AttackEffects {
        void (*select_member)(Index) noexcept = nullptr;
        Index (*selected_member)() noexcept = nullptr;
        void (*set_command_type)(Index, Index) noexcept = nullptr;
        void (*set_command_target)(Index, Index) noexcept = nullptr;
        void (*set_command_count)(Index) noexcept = nullptr;

        void SelectMember(Index member) const noexcept { select_member(member); }
        [[nodiscard]] Index SelectedMember() const noexcept { return selected_member(); }
        void SetCommandType(Index member, Index type) const noexcept { set_command_type(member, type); }
        void SetCommandTarget(Index member, Index target) const noexcept { set_command_target(member, target); }
        void SetCommandCount(Index count) const noexcept { set_command_count(count); }
    };

    enum class ReprisalField : u8 {
        Pending,
        Examining,
        Reprisal,
        ActiveBattler,
        PartyCount,
        BlockedStatus,
        ActionType,
        ActionID,
        ActionLocked,
        SuppressionExempt,
        ReprisalChance,
        Slot,
    };

    struct ReprisalInput {
        bool pending{};
        bool examining{};
        bool reprisal{};
        Index active_battler{};
        Index party_count{};
        bool blocked_status{};
        Index action_type{};
        Index action_id{};
        bool action_locked{};
        bool suppression_exempt{};
        Index reprisal_chance{};
        Index slot{};

        struct Source {
            const void* context{};
            Index (*read)(const void*, ReprisalField) noexcept = nullptr;
        };
        const Source* source{};

        [[nodiscard]] Index value(ReprisalField field) const noexcept {
            if (source && source->read) return source->read(source->context, field);
            switch (field) {
            case ReprisalField::Pending:
                return static_cast<Index>(pending);
            case ReprisalField::Examining:
                return static_cast<Index>(examining);
            case ReprisalField::Reprisal:
                return static_cast<Index>(reprisal);
            case ReprisalField::ActiveBattler:
                return active_battler;
            case ReprisalField::PartyCount:
                return party_count;
            case ReprisalField::BlockedStatus:
                return static_cast<Index>(blocked_status);
            case ReprisalField::ActionType:
                return action_type;
            case ReprisalField::ActionID:
                return action_id;
            case ReprisalField::ActionLocked:
                return static_cast<Index>(action_locked);
            case ReprisalField::SuppressionExempt:
                return static_cast<Index>(suppression_exempt);
            case ReprisalField::ReprisalChance:
                return reprisal_chance;
            case ReprisalField::Slot:
                return slot;
            }
            return 0;
        }
    };

    struct ReprisalEffects {
        void (*clear_pending)() noexcept = nullptr;
        Index (*filter_chance)(Index chance, Index slot) noexcept = nullptr;
        i32 (*roll_percent)() noexcept = nullptr;

        void ClearPending() const noexcept { clear_pending(); }
        [[nodiscard]] Index FilterChance(Index chance, Index slot) const noexcept {
            return filter_chance(chance, slot);
        }
        [[nodiscard]] i32 RollPercent() const noexcept { return roll_percent(); }
    };

    [[nodiscard]] static constexpr CancelResult CancelDefault(const CancelState& state) noexcept {
        return {kCommandExamine, true, state.player};
    }

    static constexpr void ClearTurnDefault(Slots turn_order, Index battler) noexcept {
        if (!turn_order.read || !turn_order.write) return;
        for (usize index = 0; index < turn_order.count; ++index) {
            const auto slot = turn_order.read(turn_order.context, index);
            if (slot && *slot == battler) turn_order.write(turn_order.context, index, std::nullopt);
        }
    }

    [[nodiscard]] static constexpr InsertResult InsertFirstDefault(Index cursor, Index battler,
                                                                   Slots turn_order) noexcept {
        const auto next = cursor - 1;
        if (!turn_order.write || next >= turn_order.count) return {next, false};
        turn_order.write(turn_order.context, next, battler);
        return {next, true};
    }

    template <class Callbacks>
    [[nodiscard]] static constexpr Index ApplyQueueAttacks(const AttackQueueState& state,
                                                           const Callbacks& effects) noexcept {
        Index count = state.command_count;
        if (!state.command_order.read) return count;
        while (count < state.party_count && count < state.command_order.count) {
            const auto member = state.command_order.read(state.command_order.context, count);
            if (!member) break;
            effects.SelectMember(*member);
            effects.SetCommandType(*member, kCommandAttack);
            const Index selected = effects.SelectedMember();
            effects.SetCommandTarget(selected, state.party_count);
            ++count;
            effects.SetCommandCount(count);
        }
        return count;
    }

    template <class Callbacks>
    [[nodiscard]] static constexpr bool ApplyPartyReprisal(const ReprisalInput& input,
                                                           const Callbacks& effects) noexcept {
        const auto field = [&input](ReprisalField field_name) noexcept { return input.value(field_name); };

        if (field(ReprisalField::Pending) != 0u) {
            effects.ClearPending();
            return false;
        }
        if (field(ReprisalField::Examining) != 0u) return false;

        const Index active = field(ReprisalField::ActiveBattler);
        const Index party = field(ReprisalField::PartyCount);
        if (active < party) return false;
        if (field(ReprisalField::BlockedStatus) != 0u) return false;
        if (field(ReprisalField::ActionType) == kActionAbility && field(ReprisalField::ActionID) == kTimedBlow)
            return false;
        if (field(ReprisalField::ActionLocked) != 0u && field(ReprisalField::SuppressionExempt) == 0u) return false;

        if (field(ReprisalField::Reprisal) == 0u) {
            const Index chance = field(ReprisalField::ReprisalChance);
            const Index slot = field(ReprisalField::Slot);
            const Index threshold = effects.FilterChance(chance, slot);
            const i32 roll = effects.RollPercent();
            return std::cmp_less(roll, threshold);
        }
        return true;
    }

    [[nodiscard]] static constexpr Index QueueAttackCommandsDefault(const AttackQueueState& state,
                                                                    const AttackEffects& effects) noexcept {
        if (!effects.select_member || !effects.selected_member || !effects.set_command_type ||
            !effects.set_command_target || !effects.set_command_count)
            return state.command_count;
        return ApplyQueueAttacks(state, effects);
    }

    [[nodiscard]] static constexpr bool CanPartyReprisalDefault(const ReprisalInput& input,
                                                                const ReprisalEffects& effects) noexcept {
        if (!effects.clear_pending || !effects.filter_chance || !effects.roll_percent) return false;
        return ApplyPartyReprisal(input, effects);
    }

    CancelResult (*cancel)(const CancelState&) noexcept = CancelDefault;
    void (*clear_turn)(Slots, Index) noexcept = ClearTurnDefault;
    InsertResult (*insert_first)(Index, Index, Slots) noexcept = InsertFirstDefault;
    Index (*queue_attack_commands)(const AttackQueueState&, const AttackEffects&) noexcept = QueueAttackCommandsDefault;
    bool (*can_party_reprisal)(const ReprisalInput&, const ReprisalEffects&) noexcept = CanPartyReprisalDefault;

    [[nodiscard]] bool Valid() const noexcept {
        return cancel && clear_turn && insert_first && queue_attack_commands && can_party_reprisal;
    }
};

} // namespace bof3
