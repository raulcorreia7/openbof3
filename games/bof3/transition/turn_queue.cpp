#include <bof3/combat_formulas.hpp>
#include <bof3/turn_queue.hpp>

#include "session_combat.h"
#include "session_turn_queue.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace {

using Policy = bof3::TurnQueue;

// Retail byte storage masks and empty-slot sentinel stay at the typed adapter
// boundary; the rules see wide IDs and explicit empty slots.
constexpr unsigned kDamageDefending = 1u << 1;
constexpr unsigned kActionAbilityAltPose = 1u << 2;
constexpr unsigned char kEmptySlot = 0xFFu;

struct ByteStorage {
    const unsigned char* data{};
    unsigned char* mutable_data{};
    unsigned limit{kEmptySlot};
};

std::optional<Policy::Index> read_byte(const void* context, std::size_t index) noexcept {
    const auto* storage = static_cast<const ByteStorage*>(context);
    const unsigned char value = storage->data[index];
    if (value >= storage->limit) return std::nullopt;
    return value;
}

void write_byte(void* context, std::size_t index, std::optional<Policy::Index> value) noexcept {
    const auto* storage = static_cast<const ByteStorage*>(context);
    if (!storage->mutable_data || (value && *value >= storage->limit)) return;
    storage->mutable_data[index] = value ? static_cast<unsigned char>(*value) : kEmptySlot;
}

Policy::Slots byte_slots(ByteStorage& storage, unsigned count) noexcept {
    return {count, &storage, &read_byte, &write_byte};
}

Policy::Index read_reprisal_field(const void*, Policy::ReprisalField field) noexcept {
    using enum Policy::ReprisalField;
    switch (field) {
    case Pending:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_PENDING);
    case Examining:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_EXAMINING);
    case Reprisal:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_ACTIVE);
    case ActiveBattler:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_ACTIVE_BATTLER);
    case PartyCount:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_PARTY_COUNT);
    case BlockedStatus:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_BLOCKED);
    case ActionType:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_ACTION_TYPE);
    case ActionId:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_ACTION_ID);
    case ActionLocked:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_ACTION_LOCK);
    case SuppressionExempt:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_EXEMPT);
    case ReprisalChance:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_CHANCE);
    case Slot:
        return turn_queue_reprisal_read(TURN_QUEUE_REPRISAL_SLOT);
    }
    return 0;
}

} // namespace

struct TurnQueueCancel session_turn_queue_cancel(int player, unsigned damage_flags, unsigned command_type,
                                                 unsigned action_flags) {
    const auto result = session_combat().queue.cancel({player != 0, static_cast<Policy::Index>(command_type),
                                                       (damage_flags & kDamageDefending) != 0u,
                                                       (action_flags & kActionAbilityAltPose) != 0u});
    if (result.clear_defending) damage_flags &= ~kDamageDefending;
    if (result.clear_ability_alt_pose) action_flags &= ~kActionAbilityAltPose;
    return {damage_flags, static_cast<unsigned>(result.command_type), action_flags};
}

void session_turn_queue_clear_turn(unsigned char* turn_order, unsigned count, unsigned battler) {
    ByteStorage storage{turn_order, turn_order};
    const unsigned slots = turn_order ? count : 0u;
    session_combat().queue.clear_turn(byte_slots(storage, slots), static_cast<Policy::Index>(battler));
}

unsigned session_turn_queue_insert_first(unsigned cursor, unsigned battler, unsigned char* turn_order,
                                         unsigned capacity) {
    ByteStorage storage{turn_order, turn_order};
    const unsigned slots = turn_order ? capacity : 0u;
    const auto result = session_combat().queue.insert_first(
        static_cast<Policy::Index>(cursor), static_cast<Policy::Index>(battler), byte_slots(storage, slots));
    return static_cast<unsigned>(static_cast<unsigned char>(result.cursor));
}

unsigned session_turn_queue_queue_attacks(unsigned count, const unsigned char* order, unsigned order_count,
                                          unsigned party_count) {
    ByteStorage storage{order, nullptr, party_count};
    const Policy::AttackEffects effects{
        [](Policy::Index member) noexcept { turn_queue_set_member_index(static_cast<unsigned>(member)); },
        []() noexcept { return static_cast<Policy::Index>(turn_queue_member_index()); },
        [](Policy::Index member, Policy::Index type) noexcept {
            turn_queue_set_command_type(static_cast<unsigned>(member), static_cast<unsigned>(type));
        },
        [](Policy::Index member, Policy::Index target) noexcept {
            turn_queue_set_command_target(static_cast<unsigned>(member), static_cast<unsigned>(target));
        },
        [](Policy::Index value) noexcept { turn_queue_set_command_count(static_cast<unsigned>(value)); },
    };
    const Policy::Slots slots{order ? order_count : 0u, &storage, &read_byte, nullptr};
    return static_cast<unsigned>(session_combat().queue.queue_attack_commands(
        {static_cast<Policy::Index>(count), slots, static_cast<Policy::Index>(party_count)}, effects));
}

int session_turn_queue_can_party_reprisal() {
    const Policy::ReprisalInput::Source source{nullptr, &read_reprisal_field};
    Policy::ReprisalInput input{};
    input.source = &source;
    const Policy::ReprisalEffects effects{
        []() noexcept { turn_queue_clear_reprisal_pending(); },
        [](Policy::Index chance, Policy::Index slot) noexcept {
            return static_cast<Policy::Index>(
                turn_queue_filter_crit_chance(static_cast<unsigned>(chance), static_cast<unsigned>(slot)));
        },
        []() noexcept { return turn_queue_roll_percent(); },
    };
    return session_combat().queue.can_party_reprisal(input, effects) ? 1 : 0;
}
