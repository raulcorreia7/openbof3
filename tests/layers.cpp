#include "battle/battle.hpp"
#include "game/crest.hpp"
#include "game/game.hpp"
#include "inventory/inventory.hpp"

#include <type_traits>

// Remove with the compatibility names after one release cycle.
static_assert(std::is_same_v<reborn::Inventory, reborn::inventory::Bag>);
static_assert(std::is_same_v<reborn::BattleState, reborn::battle::State>);
static_assert(std::is_same_v<reborn::BattleRules, reborn::battle::Rules>);
static_assert(std::is_same_v<reborn::BattleCommand, reborn::battle::Command>);
static_assert(std::is_same_v<reborn::State, reborn::game::State>);
static_assert(std::is_same_v<reborn::Crest, reborn::game::Crest>);
static_assert(&reborn::transact == &reborn::inventory::transact);
static_assert(&reborn::resolve == &reborn::battle::resolve);
static_assert(&reborn::step == &reborn::game::step);
