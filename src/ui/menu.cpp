#include "ui/menu.hpp"
#include <algorithm>
#include <stdexcept>

namespace reborn::ui {
std::vector<ItemId> Menu::rows(const Market& market, const Inventory& bag) const {
	if (screen == Screen::Shop) {
		if (!valid(market.items, market.shop, market.stock)) throw std::invalid_argument("Invalid stock");
		return {market.shop.stock.begin(), market.shop.stock.begin() + market.stock.count};
	}
	std::vector<ItemId> result;
	if (screen == Screen::Bag)
		for (const auto& [id, stack] : bag.stacks) result.push_back(id);
	return result;
}

std::optional<Order> Menu::input(Input key, const Market& market, const Inventory& bag) {
	notice.clear();
	if (key == Input::Back) {
		*this = {};
	} else if (key == Input::Bag && screen == Screen::Field) {
		*this = {Screen::Bag};
	} else if (screen == Screen::Dialogue && key == Input::Accept) {
		*this = {Screen::Shop};
	} else {
		const auto ids = rows(market, bag);
		if (ids.empty()) return {};
		focus = std::min(focus, ids.size() - 1);
		if (key == Input::Down) focus = (focus + 1) % ids.size();
		if (key == Input::Up) focus = focus ? focus - 1 : ids.size() - 1;
		if (key == Input::Accept && screen == Screen::Shop)
			return Order{Trade::Buy, ids[focus], 1};
	}
	return {};
}

void Menu::draw(Panel panel, const Market& market, const Inventory& bag) const {
	const int w = panel.width();
	const int h = panel.height();
	if (screen == Screen::Field) {
		panel.box(0, 0, 68, 22, ink);
		panel.text(8, 6, "I   BAG", paper);
		return;
	}
	if (screen == Screen::Dialogue) {
		panel.box(0, h - 62, w, 62, ink);
		panel.box(0, h - 62, 3, 62, gold);
		panel.text(14, h - 49, "MARKET", gold);
		panel.text(14, h - 24, "ENTER   VIEW STOCK       ESC   LEAVE", paper);
		return;
	}

	const auto ids = rows(market, bag);
	const auto selected = ids.empty() ? 0 : std::min(focus, ids.size() - 1);
	const auto start = selected > 6 ? selected - 6 : 0;
	const bool buying = screen == Screen::Shop;
	panel.box(0, 0, w, h, ink);
	panel.box(0, 0, w, 3, gold);
	panel.text(12, 16, buying ? "MARKET" : "INVENTORY", gold);
	panel.text(w - 12 - 8 * (6 + int(std::to_string(bag.coins).size())), 16,
	           "COINS " + std::to_string(bag.coins), paper);
	if (ids.empty()) panel.text(12, 52, "EMPTY", paper);
	for (auto i = start; i < std::min(ids.size(), start + 7); ++i) {
		const auto id = ids[i];
		const int y = 44 + 24 * int(i - start);
		if (i == selected) panel.box(8, y - 6, w - 16, 22, {56, 75, 110});
		const auto label = market.labels.contains(id) ? market.labels.at(id) : "ITEM";
		panel.text(16, y, label.substr(0, 20), i == selected ? gold : paper);
		const auto value = buying ? price(market.items.at(id), market.shop, Trade::Buy, Discount::None)
		                          : bag.stacks.at(id).held;
		const auto amount = std::to_string(value);
		panel.text(w - 16 - int(amount.size()) * 8, y, amount, paper);
	}
	panel.text(12, h - 47, notice, gold);
	panel.text(12, h - 22, buying ? "ENTER   BUY      ESC   LEAVE" : "ESC   CLOSE", paper);
}
}
