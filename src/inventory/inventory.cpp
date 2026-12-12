#include "inventory/inventory.hpp"

#include <algorithm>
#include <limits>
#include <set>

namespace reborn::inventory {
bool valid(const Items& items, const Bag& bag) {
	if (bag.coins < 0 || bag.stacks.size() > bag.capacity) return false;
	for (const auto& [id, stack] : bag.stacks) {
		const auto item = items.find(id);
		if (id == ItemId{} || item == items.end()) return false;
		if (stack.held == 0 && stack.equipped == 0) return false;
		const auto limit = item->second.limit;
		if (stack.held > limit || stack.equipped > limit - stack.held) return false;
	}
	return true;
}

bool valid(const Items& items, const ShopDefinition& shop, ShopState live) {
	if (shop.id == ShopId{} || shop.id != live.id || live.count > shop.stock.size() ||
	    shop.initial_count > shop.stock.size()) return false;

	std::set<ItemId> seen;
	for (auto id : shop.stock) {
		if (id == ItemId{} || !items.contains(id) || !seen.insert(id).second) return false;
	}
	return true;
}

std::int64_t price(const ItemDefinition& item, const ShopDefinition& shop,
                   Trade trade, Discount discount) {
	if ((trade != Trade::Buy && trade != Trade::Sell) ||
	    discount < Discount::None || discount > Discount::Both) return -1;

	const std::int64_t base = item.price;
	if (trade == Trade::Sell) {
		return shop.antique_dealer && item.antique ? base * 50 : base / 2;
	}

	const bool coupons = discount == Discount::Coupons || discount == Discount::Both;
	const bool flier = discount == Discount::Flier || discount == Discount::Both;
	const int percent = flier && shop.accepts_flier ? 70 : (coupons ? 80 : 100);
	return std::max<std::int64_t>(1, base * percent / 100);
}

Receipt transact(Bag& bag, const Items& items, const ShopDefinition& shop,
                 ShopState live, Order order) {
	if (!valid(items, bag) || !valid(items, shop, live) || !order.quantity ||
	    order.item == ItemId{} || !items.contains(order.item)) return {TradeError::Invalid};

	const auto& item = items.at(order.item);
	const auto unit = price(item, shop, order.trade, order.discount);
	if (unit < 0) return {TradeError::Invalid};
	const auto pos = bag.stacks.find(order.item);
	const Stack stack = pos == bag.stacks.end() ? Stack{} : pos->second;
	if (order.trade == Trade::Buy) {
		const auto end = shop.stock.begin() + live.count;
		if (std::find(shop.stock.begin(), end, order.item) == end) return {TradeError::Unavailable};
		if ((pos == bag.stacks.end() && bag.stacks.size() == bag.capacity) ||
		    order.quantity > item.limit - stack.held - stack.equipped) return {TradeError::Full};
		if (order.quantity > bag.coins / unit) return {TradeError::InsufficientFunds};

		const auto cost = unit * order.quantity;
		bag.stacks[order.item].held += order.quantity;
		bag.coins -= cost;
		return {TradeError::None, -cost};
	}

	if (!item.sellable) return {TradeError::Unavailable};
	if (order.quantity > stack.held) return {TradeError::InsufficientItems};
	const auto room = std::numeric_limits<std::int64_t>::max() - bag.coins;
	if (unit > room / order.quantity) return {TradeError::Overflow};

	const auto gain = unit * order.quantity;
	pos->second.held -= order.quantity;
	if (!pos->second.held && !stack.equipped) bag.stacks.erase(pos);
	bag.coins += gain;
	return {TradeError::None, gain};
}
}
