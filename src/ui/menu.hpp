#pragma once

#include "inventory/inventory.hpp"
#include "ui/panel.hpp"
#include <optional>
#include <string>

namespace reborn::ui {
enum class Screen { Field, Dialogue, Shop, Bag };
enum class Input { Up, Down, Accept, Back, Bag };

struct Market {
	Items items;
	ShopDefinition shop;
	ShopState stock;
	std::map<ItemId, std::string> labels;
};

// Navigation yields domain requests. Only the caller applies a transaction.
struct Menu {
	Screen screen = Screen::Field;
	std::size_t focus = 0;
	std::string notice;
	std::vector<ItemId> rows(const Market&, const Inventory&) const;
	std::optional<Order> input(Input, const Market&, const Inventory&);
	void draw(Panel, const Market&, const Inventory&) const;
};
}
