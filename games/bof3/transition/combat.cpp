#include <bof3/combat_formulas.hpp>

#include "session_combat.h"
#include "vitals.h"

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

VitalResult session_vital_update(VitalGauge gauge, VitalAction action, unsigned current, unsigned maximum, int amount) {
    using Gauge = bof3::Vitals::Gauge;
    using Action = bof3::Vitals::Action;
    static_assert(static_cast<int>(Gauge::Health) == VITAL_HP && static_cast<int>(Gauge::Ability) == VITAL_AP &&
                  static_cast<int>(Gauge::Willpower) == VITAL_WILL);
    static_assert(static_cast<int>(Action::Gain) == VITAL_GAIN && static_cast<int>(Action::Restore) == VITAL_RESTORE &&
                  static_cast<int>(Action::Spend) == VITAL_SPEND);
    const auto result = session_combat().vitals.update(
        {static_cast<Gauge>(gauge), static_cast<Action>(action), current, maximum, amount});
    return {static_cast<unsigned>(result.value), result.applied};
}

int session_vital_low_hp(VitalAction action, unsigned hp, unsigned maximum) {
    return session_combat().vitals.low_hp(static_cast<bof3::Vitals::Action>(action), hp, maximum);
}

unsigned session_vital_clear(unsigned status, unsigned mask) {
    return static_cast<unsigned>(session_combat().vitals.clear(status, mask));
}
