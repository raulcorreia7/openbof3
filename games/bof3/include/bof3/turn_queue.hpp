#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace bof3 {

// Battle/03 turn queue rules: cancel one queued battler, insert at the front,
// queue party attack commands and decide party reprisals. Every operation
// receives explicit state; adapters retain retail storage, masks and hooks.
struct TurnQueue {
    using Index = std::size_t;

    static constexpr Index kCommandExamine = 0;
    static constexpr Index kCommandAttack = 1;
    static constexpr Index kActionAbility = 4;
    static constexpr Index kTimedBlow = 161;

    // Empty queue slots are std::nullopt here. A provider or typed adapter
    // maps its own sentinel to and from this representation.
    struct Slots {
        std::size_t count{};
        void* context{};
        std::optional<Index> (*read)(const void*, std::size_t) noexcept = nullptr;
        void (*write)(void*, std::size_t, std::optional<Index>) noexcept = nullptr;

        [[nodiscard]] static constexpr Slots over(std::span<std::optional<Index>> values) noexcept {
            return {values.size(), values.data(), &read_optional, &write_optional};
        }

    private:
        [[nodiscard]] static std::optional<Index> read_optional(const void* context, std::size_t index) noexcept {
            return static_cast<const std::optional<Index>*>(context)[index];
        }

        static void write_optional(void* context, std::size_t index, std::optional<Index> value) noexcept {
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
    };

    enum class ReprisalField : std::uint8_t {
        Pending,
        Examining,
        Reprisal,
        ActiveBattler,
        PartyCount,
        BlockedStatus,
        ActionType,
        ActionId,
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
            case ReprisalField::ActionId:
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
        int (*roll_percent)() noexcept = nullptr;
    };

    [[nodiscard]] static constexpr CancelResult cancel_default(const CancelState& state) noexcept {
        return {kCommandExamine, true, state.player};
    }

    static constexpr void clear_turn_default(Slots turn_order, Index battler) noexcept {
        if (!turn_order.read || !turn_order.write) return;
        for (std::size_t index = 0; index < turn_order.count; ++index) {
            const auto slot = turn_order.read(turn_order.context, index);
            if (slot && *slot == battler) turn_order.write(turn_order.context, index, std::nullopt);
        }
    }

    [[nodiscard]] static constexpr InsertResult insert_first_default(Index cursor, Index battler,
                                                                     Slots turn_order) noexcept {
        const auto next = cursor - 1;
        if (!turn_order.write || next >= turn_order.count) return {next, false};
        turn_order.write(turn_order.context, next, battler);
        return {next, true};
    }

    template <class Callbacks>
    [[nodiscard]] static constexpr Index apply_queue_attacks(const AttackQueueState& state,
                                                             const Callbacks& effects) noexcept {
        Index count = state.command_count;
        if (!state.command_order.read) return count;
        while (count < state.party_count && count < state.command_order.count) {
            const auto member = state.command_order.read(state.command_order.context, count);
            if (!member) break;
            effects.select_member(*member);
            effects.set_command_type(*member, kCommandAttack);
            const Index selected = effects.selected_member();
            effects.set_command_target(selected, state.party_count);
            ++count;
            effects.set_command_count(count);
        }
        return count;
    }

    template <class Callbacks>
    [[nodiscard]] static constexpr bool apply_party_reprisal(const ReprisalInput& input,
                                                             const Callbacks& effects) noexcept {
        const auto field = [&input](ReprisalField field_name) noexcept { return input.value(field_name); };

        if (field(ReprisalField::Pending) != 0u) {
            effects.clear_pending();
            return false;
        }
        if (field(ReprisalField::Examining) != 0u) return false;

        const Index active = field(ReprisalField::ActiveBattler);
        const Index party = field(ReprisalField::PartyCount);
        if (active < party) return false;
        if (field(ReprisalField::BlockedStatus) != 0u) return false;
        if (field(ReprisalField::ActionType) == kActionAbility && field(ReprisalField::ActionId) == kTimedBlow)
            return false;
        if (field(ReprisalField::ActionLocked) != 0u && field(ReprisalField::SuppressionExempt) == 0u) return false;

        if (field(ReprisalField::Reprisal) == 0u) {
            const Index chance = field(ReprisalField::ReprisalChance);
            const Index slot = field(ReprisalField::Slot);
            const Index threshold = effects.filter_chance(chance, slot);
            const int roll = effects.roll_percent();
            return std::cmp_less(roll, threshold);
        }
        return true;
    }

    [[nodiscard]] static constexpr Index queue_attack_commands_default(const AttackQueueState& state,
                                                                       const AttackEffects& effects) noexcept {
        if (!effects.select_member || !effects.selected_member || !effects.set_command_type ||
            !effects.set_command_target || !effects.set_command_count)
            return state.command_count;
        return apply_queue_attacks(state, effects);
    }

    [[nodiscard]] static constexpr bool can_party_reprisal_default(const ReprisalInput& input,
                                                                   const ReprisalEffects& effects) noexcept {
        if (!effects.clear_pending || !effects.filter_chance || !effects.roll_percent) return false;
        return apply_party_reprisal(input, effects);
    }

    CancelResult (*cancel)(const CancelState&) noexcept = cancel_default;
    void (*clear_turn)(Slots, Index) noexcept = clear_turn_default;
    InsertResult (*insert_first)(Index, Index, Slots) noexcept = insert_first_default;
    Index (*queue_attack_commands)(const AttackQueueState&,
                                   const AttackEffects&) noexcept = queue_attack_commands_default;
    bool (*can_party_reprisal)(const ReprisalInput&, const ReprisalEffects&) noexcept = can_party_reprisal_default;

    [[nodiscard]] bool valid() const noexcept {
        return cancel && clear_turn && insert_first && queue_attack_commands && can_party_reprisal;
    }
};

} // namespace bof3
