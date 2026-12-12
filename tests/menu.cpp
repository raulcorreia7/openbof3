#include "ui/menu.hpp"
#include <engine/render_headless.hpp>
#include <stdexcept>

using namespace reborn;
using namespace reborn::ui;
using namespace reborn::presentation;

void check(bool ok, const char* message) {
	if (!ok) throw std::runtime_error(message);
}

int main() {
	const ItemId a{1}, b{2}, c{3};
	const Market market{{{a,{5,2}}, {b,{8,3}}, {c,{1,2}}},
	                    {ShopId{1},{a,b,c},3}, {ShopId{1},2}, {{a,"A"},{b,"B"}}};
	Inventory bag{10, 2};
	Menu menu{Screen::Dialogue};
	check(!menu.input(Input::Accept, market, bag) && menu.screen == Screen::Shop, "dialogue input leaked");
	check(menu.rows(market, bag) == std::vector{a,b}, "live stock");
	menu.input(Input::Up, market, bag);
	check(menu.focus == 1, "wrap up");
	auto request = menu.input(Input::Accept, market, bag);
	check(request && request->item == b && bag.coins == 10, "navigation changed bag");
	auto buy = [&] { return transact(bag, market.items, market.shop, market.stock, *request); };
	check(buy().delta == -8 && bag.coins == 2, "wrong purchase price");
	const auto before = bag;
	check(buy().error == TradeError::InsufficientFunds && bag == before, "failed order changed bag");
	menu.input(Input::Back, market, bag);
	menu.input(Input::Bag, market, bag);
	check(menu.rows(market, bag) == std::vector{b}, "bag did not refresh");

	for (const auto view : {viewport({1},4,3), viewport({2},16,9), viewport({3},21,9)}) {
		for (auto screen : {Screen::Field, Screen::Bag, Screen::Shop, Screen::Dialogue}) {
			Scene scene{{200,80}};
			Menu{screen}.draw({scene,view}, market,bag);
			check(scene.draws.size() > 2, "empty panel");
			for (const auto& draw : scene.draws) {
				const auto& edge = std::get<engine::render::Quad>(draw.content).vertices[2];
				const int x = draw.x - scene.camera.x - view.safe.x;
				const int y = draw.y - scene.camera.y - view.safe.y;
				check(x >= 0 && y >= 0 && x + edge.x <= view.safe.width &&
				      y + edge.y <= view.safe.height, "outside safe area");
			}
		}
	}
}
