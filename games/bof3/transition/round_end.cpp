#include <bof3/combat_formulas.hpp>
#include <bof3/round_end.hpp>

#include "session_combat.h"
#include "session_round_end.h"

#include <cstdint>

namespace {
const bof3::RoundEnd& rules() {
    return session_combat().round;
}
} // namespace

extern "C" {
int session_round_end_status_applies(int unlocked, unsigned status, unsigned mask) {
    return rules().status_applies(unlocked != 0, static_cast<std::uint16_t>(status), static_cast<std::uint16_t>(mask))
               ? 1
               : 0;
}

struct RoundEndRecovery session_round_end_recover_status(unsigned status, unsigned counter, unsigned mask,
                                                         int recovered) {
    const auto result = rules().recover_status(static_cast<std::uint16_t>(status), static_cast<std::uint8_t>(counter),
                                               static_cast<std::uint16_t>(mask), recovered != 0);
    return {result.status, result.counter, result.recovered ? 1 : 0};
}

struct RoundEndMessage session_round_end_recovery_message(unsigned count, unsigned multi, unsigned single) {
    const auto message = rules().recovery_message(count, multi, single);
    return {message.event_id, message.single ? 1 : 0};
}

struct RoundEndFollowUp session_round_end_poison_followup(void) {
    const auto follow = rules().poison_followup();
    return {follow.mode, follow.step, follow.pick, follow.sub_step, follow.target_flags};
}

struct RoundEndTurn session_round_end_party_turn(unsigned formation, unsigned character_id, int dragon_form,
                                                 unsigned battle_dragon_form, unsigned weapon, unsigned armor,
                                                 unsigned accessory_first, unsigned accessory_second, unsigned status,
                                                 unsigned hp, unsigned max_hp) {
    const bof3::RoundEnd::PartyTurnInput input{
        static_cast<std::uint8_t>(formation),
        static_cast<std::uint8_t>(character_id),
        dragon_form != 0,
        static_cast<std::uint8_t>(battle_dragon_form),
        static_cast<std::uint8_t>(weapon),
        static_cast<std::uint8_t>(armor),
        static_cast<std::uint8_t>(accessory_first),
        static_cast<std::uint8_t>(accessory_second),
        static_cast<std::uint16_t>(status),
        static_cast<std::uint16_t>(hp),
        static_cast<std::uint16_t>(max_hp),
    };
    const auto turn = rules().party_turn(input);
    return {static_cast<std::int16_t>(turn.hp_change), static_cast<std::int16_t>(turn.ap_change)};
}

struct RoundEndTurn session_round_end_enemy_turn(unsigned status, unsigned max_hp) {
    const bof3::RoundEnd::EnemyTurnInput input{static_cast<std::uint16_t>(status), static_cast<std::uint16_t>(max_hp)};
    const auto turn = rules().enemy_turn(input);
    return {static_cast<std::int16_t>(turn.hp_change), static_cast<std::int16_t>(turn.ap_change)};
}

int session_round_end_turn_active(int16_t hp_change, int16_t ap_change) {
    return rules().turn_active(hp_change, ap_change) ? 1 : 0;
}

struct RoundEndFollowUp session_round_end_turn_followup(int16_t hp_change, int16_t ap_change) {
    const auto follow = rules().turn_followup(hp_change, ap_change);
    return {follow.mode, follow.step, follow.pick, follow.sub_step, follow.target_flags};
}
}
