#include <bof3/combat_formulas.hpp>

#include "session_combat.h"

int session_extra_turn(int agility, int average, int maximum) {
    return session_combat().extra_turn(agility, average, maximum);
}

unsigned session_escape_base(int difference, const unsigned char* thresholds, unsigned count) {
    return session_combat().escape_base(difference, {thresholds, count});
}

unsigned session_escape_points(unsigned base, unsigned attempt, int low_hp) {
    return session_combat().escape_points(base, attempt, low_hp != 0);
}

unsigned session_party_defense(unsigned total, unsigned count, unsigned target) {
    return static_cast<unsigned>(session_combat().party_defense(total, count, target));
}

int session_poison_damage(unsigned hp) {
    return static_cast<int>(session_combat().poison_damage(hp));
}
