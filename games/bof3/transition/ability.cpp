#include <bof3/ability_rules.hpp>
#include <bof3/types.hpp>

#include "ability_session.h"

namespace {
using Panel = bof3::AbilityRules::Panel;
static_assert(static_cast<bof3::u32>(Panel::Healing) == PANEL_HEALING &&
              static_cast<bof3::u32>(Panel::Assist) == PANEL_ASSIST &&
              static_cast<bof3::u32>(Panel::Attack) == PANEL_ATTACK &&
              static_cast<bof3::u32>(Panel::Skill) == PANEL_SKILL &&
              static_cast<bof3::u32>(Panel::Stock) == PANEL_STOCK);
} // namespace

bof3::u32 session_ability_panel(bof3::u32 type, bof3::i32 counting) {
    return static_cast<bof3::u32>(session_abilities().panel(type, counting ? Panel::Stock : Panel::Healing));
}

bof3::i32 session_ability_learn(bof3::u8* ids, bof3::u32 size, bof3::u8 id, bof3::u32 panel) {
    if (!ids) return 0;
    return session_abilities().learn(std::span{ids, size}, id, static_cast<Panel>(panel));
}

bof3::u32 session_ability_count(const bof3::u8* ids, bof3::u32 size) {
    if (!ids) return 0;
    return static_cast<bof3::u32>(bof3::InventoryRules::occupied(std::span{ids, size}));
}

bof3::u32 session_ability_element(bof3::u32 flags) {
    return session_abilities().element(flags);
}

bof3::u32 session_ability_cost(bof3::u32 cost, bof3::i32 spirit, bof3::i32 shaman) {
    return session_abilities().cost(cost, spirit != 0, shaman != 0);
}
