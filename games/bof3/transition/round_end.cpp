#include <bof3/combat_formulas.hpp>
#include <bof3/round_end.hpp>
#include <bof3/types.hpp>

#include "session_combat.h"
#include "session_round_end.h"

using bof3::i16;
using bof3::u16;
using bof3::u8;

namespace {
const bof3::RoundEnd& rules() {
    return session_combat().round;
}
} // namespace

extern "C" {
bof3::i32 session_round_end_status_applies(bof3::i32 unlocked, bof3::u32 status, bof3::u32 mask) {
    return rules().status_applies(unlocked != 0, static_cast<u16>(status), static_cast<u16>(mask)) ? 1 : 0;
}

struct RoundEndRecovery session_round_end_recover_status(bof3::u32 status, bof3::u32 counter, bof3::u32 mask,
                                                         bof3::i32 recovered) {
    const auto result = rules().recover_status(static_cast<u16>(status), static_cast<u8>(counter),
                                               static_cast<u16>(mask), recovered != 0);
    return {result.status, result.counter, result.recovered ? 1 : 0};
}

struct RoundEndMessage session_round_end_recovery_message(bof3::u32 count, bof3::u32 multi, bof3::u32 single) {
    const auto message = rules().recovery_message(count, multi, single);
    return {message.event_id, message.single ? 1 : 0};
}

struct RoundEndFollowUp session_round_end_poison_followup(void) {
    const auto follow = rules().poison_followup();
    return {follow.mode, follow.step, follow.pick, follow.sub_step, follow.target_flags};
}

struct RoundEndTurn session_round_end_party_turn(bof3::u32 formation, bof3::u32 character_id, bof3::i32 dragon_form,
                                                 bof3::u32 battle_dragon_form, bof3::u32 weapon, bof3::u32 armor,
                                                 bof3::u32 accessory_first, bof3::u32 accessory_second,
                                                 bof3::u32 status, bof3::u32 hp, bof3::u32 max_hp) {
    const bof3::RoundEnd::PartyTurnInput input{
        static_cast<u8>(formation),
        static_cast<u8>(character_id),
        dragon_form != 0,
        static_cast<u8>(battle_dragon_form),
        static_cast<u8>(weapon),
        static_cast<u8>(armor),
        static_cast<u8>(accessory_first),
        static_cast<u8>(accessory_second),
        static_cast<u16>(status),
        static_cast<u16>(hp),
        static_cast<u16>(max_hp),
    };
    const auto turn = rules().party_turn(input);
    return {static_cast<i16>(turn.hp_change), static_cast<i16>(turn.ap_change)};
}

struct RoundEndTurn session_round_end_enemy_turn(bof3::u32 status, bof3::u32 max_hp) {
    const bof3::RoundEnd::EnemyTurnInput input{static_cast<u16>(status), static_cast<u16>(max_hp)};
    const auto turn = rules().enemy_turn(input);
    return {static_cast<i16>(turn.hp_change), static_cast<i16>(turn.ap_change)};
}

bof3::i32 session_round_end_turn_active(i16 hp_change, i16 ap_change) {
    return rules().turn_active(hp_change, ap_change) ? 1 : 0;
}

struct RoundEndFollowUp session_round_end_turn_followup(i16 hp_change, i16 ap_change) {
    const auto follow = rules().turn_followup(hp_change, ap_change);
    return {follow.mode, follow.step, follow.pick, follow.sub_step, follow.target_flags};
}
}
