#pragma once

#ifdef __cplusplus
namespace bof3 {
struct AbilityRules;
}
const bof3::AbilityRules& session_abilities();

extern "C" {
#endif

enum AbilityPanel
#ifdef __cplusplus
    : unsigned char
#endif
{
    PANEL_HEALING,
    PANEL_ASSIST,
    PANEL_ATTACK,
    PANEL_SKILL,
    PANEL_STOCK
};
unsigned session_ability_panel(unsigned type, int counting);
int session_ability_learn(unsigned char* ids, unsigned size, unsigned char id, unsigned panel);
unsigned session_ability_count(const unsigned char* ids, unsigned size);
unsigned session_ability_element(unsigned flags);
unsigned session_ability_cost(unsigned cost, int spirit, int shaman);

#ifdef __cplusplus
}
#endif
