#pragma once

#ifdef __cplusplus
namespace bof3 {
struct CombatFormulas;
}
const bof3::CombatFormulas& session_combat();

extern "C" {
#endif

int session_extra_turn(int agility, int average, int maximum);
unsigned session_escape_base(int difference, const unsigned char* thresholds, unsigned count);
unsigned session_escape_points(unsigned base, unsigned attempt, int low_hp);
unsigned session_party_defense(unsigned total, unsigned count, unsigned target);
int session_poison_damage(unsigned hp);

#ifdef __cplusplus
}
#endif
