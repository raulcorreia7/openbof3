#pragma once

#ifdef __cplusplus
namespace bof3 {
struct CombatFormulas;
}
const bof3::CombatFormulas& session_combat();

extern "C" {
#endif

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ENTRY_SKIP,
    ENTRY_DOWN,
    ENTRY_UP
};
enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ENTRY_CHILD,
    ENTRY_ADULT,
    ENTRY_BOSS
};
struct EntryView {
    int rise;
    unsigned speed, refresh, sprites;
};
struct EntryView session_entry_view(int target, int height, unsigned direction, int stream);
int session_entry_ready(int actors, int archive, int moving);
unsigned session_entry_archive(int scripted, int adult);

int session_extra_turn(int agility, int average, int maximum);
unsigned session_escape_base(int difference, const unsigned char* thresholds, unsigned count);
unsigned session_escape_points(unsigned base, unsigned attempt, int low_hp);
unsigned session_party_defense(unsigned total, unsigned count, unsigned target);
int session_poison_damage(unsigned hp);

#ifdef __cplusplus
}
#endif
