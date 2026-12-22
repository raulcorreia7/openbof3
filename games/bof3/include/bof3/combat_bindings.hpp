#pragma once

#include <bof3/ability_rules.hpp>
#include <bof3/battle_members.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/party_gather.hpp>
#include <bof3/scripted_battle.hpp>
#include <bof3/shop_prices.hpp>

#include <tuple>

namespace bof3 {

struct CombatBindings {
    const InventoryRules* inventory{};
    const ShopPrices* shop{};
    const AbilityRules* abilities{};
    const CombatFormulas* formulas{};
    PartyGather* gather{};
    ScriptedBattle* battle{};
    BattleMembers members{};
    bool (*advance_battle)(ScriptedBattle&, ScriptedBattle::Event) noexcept =
        [](ScriptedBattle& battle, ScriptedBattle::Event event) noexcept { return battle.Advance(event); };

    [[nodiscard]] auto Resources(this auto& self) noexcept {
        return std::tie(self.inventory, self.shop, self.abilities, self.formulas, self.gather, self.battle);
    }

    [[nodiscard]] bool Valid() const noexcept {
        return inventory && inventory->Valid() && shop && shop->Valid() && abilities && abilities->Valid() &&
               formulas && formulas->Valid() && gather && battle && advance_battle && members.Valid();
    }
};

} // namespace bof3
