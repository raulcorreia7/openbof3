#include <bof3/ability_rules.hpp>

#include "ability_session.h"

namespace {
using Panel = bof3::AbilityRules::Panel;
static_assert(static_cast<unsigned>(Panel::Healing) == PANEL_HEALING &&
              static_cast<unsigned>(Panel::Assist) == PANEL_ASSIST &&
              static_cast<unsigned>(Panel::Attack) == PANEL_ATTACK &&
              static_cast<unsigned>(Panel::Skill) == PANEL_SKILL && static_cast<unsigned>(Panel::Stock) == PANEL_STOCK);
} // namespace

unsigned session_ability_panel(unsigned type, int counting) {
    return static_cast<unsigned>(session_abilities().panel(type, counting ? Panel::Stock : Panel::Healing));
}

int session_ability_learn(unsigned char* ids, unsigned size, unsigned char id, unsigned panel) {
    if (!ids) return 0;
    return session_abilities().learn(std::span{ids, size}, id, static_cast<Panel>(panel));
}

unsigned session_ability_count(const unsigned char* ids, unsigned size) {
    if (!ids) return 0;
    return static_cast<unsigned>(bof3::InventoryRules::occupied(std::span{ids, size}));
}

unsigned session_ability_element(unsigned flags) {
    return session_abilities().element(flags);
}

unsigned session_ability_cost(unsigned cost, int spirit, int shaman) {
    return session_abilities().cost(cost, spirit != 0, shaman != 0);
}
