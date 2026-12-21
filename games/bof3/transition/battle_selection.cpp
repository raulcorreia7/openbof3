#include <bof3/battle_selection.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "session_battle_selection.h"
#include "session_combat.h"

#include <array>
#include <span>

namespace {

using Policy = bof3::BattleSelection;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using bof3::usize;

const Policy& rules() {
    return session_combat().selection;
}

struct StateView {
    std::array<Policy::Combatant, BATTLE_SELECTION_PARTY_SLOTS> party{};
    std::array<Policy::Combatant, BATTLE_SELECTION_ENEMY_SLOTS> enemies{};
    Policy::State state{};

    explicit StateView(const BattleSelectionState& raw) noexcept {
        for (usize i = 0; i < party.size(); ++i) {
            const auto& source = raw.party[i];
            party[i] = {
                source.present != 0u,
                static_cast<u16>(source.status),
                static_cast<u32>(source.action_flags),
                static_cast<u16>(source.agility),
            };
        }
        for (usize i = 0; i < enemies.size(); ++i) {
            const auto& source = raw.enemies[i];
            enemies[i] = {
                source.present != 0u,
                static_cast<u16>(source.status),
                static_cast<u32>(source.action_flags),
                static_cast<u16>(source.agility),
            };
        }
        state.party = party;
        state.enemies = enemies;
        state.surprise = static_cast<u8>(raw.surprise);
        state.action_lock = static_cast<u8>(raw.action_lock);
        state.preemptive_turn = raw.preemptive != 0u;
    }
};

} // namespace

extern "C" {

int session_battle_selection_blocked(const BattleSelectionState* state, unsigned slot) {
    StateView view(*state);
    return rules().blocked(view.state, static_cast<u8>(slot & 0xFFu)) ? 1 : 0;
}

unsigned session_battle_selection_target_next(const BattleSelectionState* state, unsigned start_slot) {
    StateView view(*state);
    const auto& policy = rules();
    return static_cast<unsigned>(policy.target_next(view.state, static_cast<u8>(start_slot & 0xFFu), policy));
}

unsigned session_battle_selection_target_prev(const BattleSelectionState* state, unsigned slot) {
    StateView view(*state);
    const auto& policy = rules();
    return static_cast<unsigned>(policy.target_prev(view.state, static_cast<u8>(slot & 0xFFu), policy));
}

int session_battle_selection_can_command(const BattleSelectionState* state, unsigned slot) {
    StateView view(*state);
    return rules().can_command(view.state, static_cast<u8>(slot & 0xFFu)) ? 1 : 0;
}

int session_battle_selection_can_act(const BattleSelectionState* state, unsigned slot) {
    StateView view(*state);
    return rules().can_act(view.state, static_cast<u8>(slot & 0xFFu)) ? 1 : 0;
}

unsigned session_battle_selection_build_command_order(const BattleSelectionState* state, unsigned char* order,
                                                      unsigned order_count) {
    if (!state || !order || order_count < BATTLE_SELECTION_ORDER_SLOTS) return 0;
    std::array<u8, BATTLE_SELECTION_ORDER_SLOTS> output{};
    StateView view(*state);
    const auto& policy = rules();
    const auto count = policy.build_command_order(view.state, output, policy);
    for (unsigned i = 0; i < BATTLE_SELECTION_ORDER_SLOTS; ++i) order[i] = static_cast<unsigned char>(output[i]);
    return static_cast<unsigned>(count);
}

BattleSelectionMember session_battle_selection_next_command_member(const BattleSelectionState* state,
                                                                   const unsigned char* order, unsigned order_count,
                                                                   unsigned command_count, unsigned member_index) {
    std::array<u8, BATTLE_SELECTION_ORDER_SLOTS> slots{};
    const unsigned limit = order_count < static_cast<unsigned>(BATTLE_SELECTION_ORDER_SLOTS)
                               ? order_count
                               : static_cast<unsigned>(BATTLE_SELECTION_ORDER_SLOTS);
    if (order) {
        for (unsigned i = 0; i < limit; ++i) slots[i] = static_cast<u8>(order[i]);
    }
    StateView view(*state);
    const auto result =
        rules().next_command_member(view.state, std::span<const u8>{slots.data(), limit},
                                    static_cast<usize>(command_count), static_cast<u8>(member_index & 0xFFu));
    return {
        static_cast<unsigned char>(result.member),
        static_cast<unsigned>(result.count),
        static_cast<unsigned char>(result.member_index),
        static_cast<unsigned char>(result.finished),
    };
}

} // extern "C"
