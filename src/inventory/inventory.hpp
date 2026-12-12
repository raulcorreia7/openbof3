#pragma once

#include <cstdint>
#include <map>
#include <vector>

namespace reborn {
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

struct Inventory {
	std::int64_t coins = 0;
	std::uint32_t capacity = 0;
	std::map<ItemId, Stack> stacks;
	bool operator==(const Inventory&) const = default;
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

bool valid(const Items&, const Inventory&);
bool valid(const Items&, const ShopDefinition&, ShopState);
std::int64_t price(const ItemDefinition&, const ShopDefinition&, Trade, Discount);
Receipt transact(Inventory&, const Items&, const ShopDefinition&, ShopState, Order);
}
