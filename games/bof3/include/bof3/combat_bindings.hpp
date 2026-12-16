#pragma once

#include <bof3/ability_rules.hpp>
#include <bof3/battle_party.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/scripted_battle.hpp>
#include <bof3/shop_prices.hpp>

#include <tuple>

namespace bof3 {

struct CombatBindings {
    const InventoryRules* inventory{};
    const ShopPrices* shop{};
    const AbilityRules* abilities{};
    const CombatFormulas* formulas{};
    BattleParty* lineup{};
    ScriptedBattle* battle{};
    bool (*advance_battle)(ScriptedBattle&, ScriptedBattle::Event) noexcept =
        [](ScriptedBattle& battle, ScriptedBattle::Event event) noexcept { return battle.advance(event); };

    [[nodiscard]] auto resources(this auto& self) noexcept {
        return std::tie(self.inventory, self.shop, self.abilities, self.formulas, self.lineup, self.battle);
    }

    [[nodiscard]] bool valid() const noexcept {
        return inventory && inventory->valid() && shop && shop->valid() && abilities && abilities->valid() &&
               formulas && formulas->valid() && lineup && battle && advance_battle;
    }
};

} // namespace bof3
