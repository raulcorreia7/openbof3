#include "inventory/inventory.hpp"

#include <limits>
#include <stdexcept>

using namespace reborn::inventory;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const ItemId last{12};
	const ItemId first{1};
	Items items;
	ShopDefinition shop{ShopId{8}, {}, 11, true, true};
	for (unsigned i = 1; i <= 12; ++i) {
		items.emplace(ItemId{i}, ItemDefinition{11, 300});
		shop.stock.push_back(ItemId{i});
	}
	ShopState live{shop.id, shop.initial_count};
	Bag bag{20, 1, {}};
	auto reject = [&](Order order, TradeError reason) {
		const auto before = bag;
		const auto receipt = transact(bag, items, shop, live, order);
		check(receipt.error == reason && !receipt.delta && before == bag, "non-atomic rejection");
	};
	const Order buy{Trade::Buy, last, 2, Discount::Both};
	reject(buy, TradeError::Unavailable);
	live.count = 12;
	check(transact(bag, items, shop, live, buy).delta == -14, "flier over coupons");
	check(shop.initial_count == 11 && bag.coins == 6 && bag.stacks.at(last).held == 2, "live stock");
	reject({Trade::Buy, first, 1}, TradeError::Full);
	reject({Trade::Buy, last, 1}, TradeError::InsufficientFunds);
	const auto unknown_trade = static_cast<Trade>(2);
	const auto unknown_discount = static_cast<Discount>(4);
	reject({unknown_trade, last, 1}, TradeError::Invalid);
	reject({Trade::Sell, last, 1, unknown_discount}, TradeError::Invalid);
	reject({Trade::Buy, last, 1, unknown_discount}, TradeError::Invalid);
	check(price(items.at(last), shop, unknown_trade, Discount::None) < 0 &&
	      price(items.at(last), shop, Trade::Buy, unknown_discount) < 0, "invalid quote");
	reject({Trade::Sell, last, 3}, TradeError::InsufficientItems);
	reject({Trade::Sell, last, 0}, TradeError::Invalid);
	check(transact(bag, items, shop, live, {Trade::Sell, last, 2}).delta == 10 &&
	      bag.coins == 16 && bag.stacks.empty(), "floor unit resale and release slot");

	shop.stock[0] = last;
	reject(buy, TradeError::Invalid);
	shop.stock[0] = ItemId{50};
	reject(buy, TradeError::Invalid);
	shop.stock[0] = first;
	live.count = 13;
	reject(buy, TradeError::Invalid);
	live.count = 12;
	shop.accepts_flier = false;
	check(price(items.at(first), shop, Trade::Buy, Discount::Both) == 8, "coupon fallback");
	items.at(first) = {1, 300, false};
	bag.coins = 400;
	bag.stacks[first] = {0, 1};
	check(transact(bag, items, shop, live, {Trade::Buy, first, 299, Discount::Coupons}).delta ==
	      -299, "minimum price and wide quantities");
	reject({Trade::Buy, first, 1}, TradeError::Full);
	reject({Trade::Sell, first, 1}, TradeError::Unavailable);
	items.at(first) = {11, 300, true, true};
	reject({Trade::Sell, first, 300}, TradeError::InsufficientItems);
	check(transact(bag, items, shop, live, {Trade::Sell, first, 299}).delta == 164450 &&
	      bag.stacks.at(first) == Stack{0, 1}, "antique premium and equipped copy");

	const auto maximum = std::numeric_limits<std::uint32_t>::max();
	items.at(last) = {maximum, maximum, true, true};
	bag = {std::numeric_limits<std::int64_t>::max(), 1, {}};
	reject({Trade::Buy, last, maximum}, TradeError::InsufficientFunds);
	bag.stacks[last] = {maximum, 0};
	reject({Trade::Sell, last, 1}, TradeError::Overflow);
	bag.coins = 0;
	reject({Trade::Sell, last, maximum}, TradeError::Overflow);
}
