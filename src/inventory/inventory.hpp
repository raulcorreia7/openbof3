#pragma once

#include <cstdint>
#include <map>
#include <vector>

namespace reborn::inventory {
enum class ItemId : std::uint32_t {};
enum class ShopId : std::uint32_t {};

struct ItemDefinition {
	std::uint32_t price;
	std::uint32_t limit;
	bool sellable = true;
	bool antique = false;
};
using Items = std::map<ItemId, ItemDefinition>;

struct Stack {
	std::uint32_t held = 0;
	std::uint32_t equipped = 0;
	bool operator==(const Stack&) const = default;
};

struct Bag {
	std::int64_t coins = 0;
	std::uint32_t capacity = 0;
	std::map<ItemId, Stack> stacks;
	bool operator==(const Bag&) const = default;
};

struct ShopDefinition {
	ShopId id;
	std::vector<ItemId> stock;
	std::uint32_t initial_count;
	bool antique_dealer = false;
	bool accepts_flier = false;
};

struct ShopState {
	ShopId id;
	std::uint32_t count;
	bool operator==(const ShopState&) const = default;
};

enum class Discount { None, Coupons, Flier, Both };
enum class Trade { Buy, Sell };
struct Order {
	Trade trade;
	ItemId item;
	std::uint32_t quantity;
	Discount discount = Discount::None;
};

enum class TradeError {
	None, Invalid, Unavailable, Full, InsufficientFunds, InsufficientItems, Overflow
};
struct Receipt {
	TradeError error;
	std::int64_t delta = 0;
};

// Checks owned stacks against item limits, including equipped copies.
bool valid(const Items&, const Bag&);
// All stock IDs must resolve once, even those hidden by the current count.
bool valid(const Items&, const ShopDefinition&, ShopState);
// Returns the unit quote before quantity and availability checks.
std::int64_t price(const ItemDefinition&, const ShopDefinition&, Trade, Discount);
// Apply a confirmed order atomically. The caller supplies earned discounts and live stock.
Receipt transact(Bag&, const Items&, const ShopDefinition&, ShopState, Order);
}

// Compatibility names for one release cycle.
namespace reborn {
using Inventory = inventory::Bag;
using inventory::ItemId;
using inventory::ShopId;
using inventory::ItemDefinition;
using inventory::Items;
using inventory::Stack;
using inventory::ShopDefinition;
using inventory::ShopState;
using inventory::Discount;
using inventory::Trade;
using inventory::Order;
using inventory::TradeError;
using inventory::Receipt;
using inventory::valid;
using inventory::price;
using inventory::transact;
}
