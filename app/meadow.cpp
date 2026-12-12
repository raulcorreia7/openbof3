#include "crossing.hpp"
#include "ui/menu.hpp"
#include <engine/render_presenter.hpp>
#include <engine/fixed_step_clock.hpp>
#include <SDL3/SDL.h>
#include <deque>
#include <thread>
#include <algorithm>
#include <iostream>

using namespace reborn::field;
using namespace reborn::presentation;
using namespace engine::render;

namespace reborn::app {
const ItemId herb{1}, leaf{2}, seed{3};
const ui::Market market{
	{{herb,{7,9}}, {leaf,{12,5}}, {seed,{35,3}}},
	{ShopId{1}, {herb,leaf,seed}, 3}, {ShopId{1},3},
	{{herb,"HERB"}, {leaf,"TEA LEAF"}, {seed,"LOTUS SEED"}}
};

void navigate(ui::Menu& menu, Inventory& bag, SDL_Keycode key) {
	using ui::Input;
	Input action;
	switch (key) {
	case SDLK_I: action = Input::Bag; break;
	case SDLK_UP: action = Input::Up; break;
	case SDLK_DOWN: action = Input::Down; break;
	case SDLK_RETURN: action = Input::Accept; break;
	case SDLK_ESCAPE: action = Input::Back; break;
	default: return;
	}
	if (auto order = menu.input(action, market, bag)) {
		const auto receipt = transact(bag, market.items, market.shop, market.stock, *order);
		switch (receipt.error) {
		case TradeError::None: menu.notice = "BOUGHT"; break;
		case TradeError::InsufficientFunds: menu.notice = "NOT ENOUGH COINS"; break;
		case TradeError::Full: menu.notice = "BAG FULL"; break;
		default: menu.notice = "UNAVAILABLE"; break;
		}
	}
}
}

int main(int argc, char** argv) try {
	using namespace reborn::app;
	using reborn::ui::Screen;
	Settings settings;
	bool gpu = false, verify = false;
	for (int i = 1; i < argc; ++i) {
		const std::string_view flag(argv[i]);
		if (flag == "--gpu") gpu = true;
		else if (flag == "--verify") verify = true;
		else if (flag == "--classic") settings.widescreen = false;
		else if (flag == "--reduced-motion") settings.reduced_motion = true;
		else if (flag == "--scale" && i + 1 < argc) {
			const std::string_view value(argv[++i]);
			if (value.size() != 1 || value[0] < '1' || value[0] > '3')
				throw std::invalid_argument("Scale must be 1, 2 or 3");
			settings.scale = value[0] - '0';
		} else throw std::invalid_argument("reborn_meadow [--classic] [--scale 1..3] [--reduced-motion] [--gpu] [--verify]");
	}
	const auto view = viewport(settings, 16, 9);
	const int width = view.width, height = view.height;
	const auto mode = !gpu ? Presentation::software : verify ? Presentation::offscreen_gpu : Presentation::gpu;
	Presenter display(width, height, "Meadow", mode);
	Meadow meadow;
	reborn::ui::Menu menu;
	std::optional<reborn::ui::Duel> duel;
	reborn::Inventory bag{30, 4};
	using Clock = std::chrono::steady_clock;
	engine::FixedStepClock clock(step_time);
	auto last = Clock::now();
	auto previous = meadow.player;
	std::deque<Direction> moves;
	for (;;) {
		const auto now = Clock::now();
		const auto time = std::chrono::duration_cast<reborn::ui::Duel::Time>(now.time_since_epoch());
		auto ticks = clock.advance(now - last);
		last = now;
		while (ticks > 0) {
			previous = meadow.player;
			if (moves.empty()) break;
			const auto trigger = meadow.walk(moves.front());
			moves.pop_front();
			if (trigger == Trigger::Market) {
				moves.clear();
				menu = {Screen::Dialogue};
			} else if (trigger == Trigger::Crossing) {
				moves.clear();
				duel = crossing();
			}
			--ticks;
		}
		auto scene = sample(previous, meadow, view, clock.remainder(), settings.reduced_motion);
		if (duel) duel->draw({scene, view}, time, settings.reduced_motion);
		else menu.draw({scene, view}, market, bag);
		if (verify) {
			Framebuffer frame(width, height);
			frame.clear(scene.background);
			frame.draw(scene.draws, scene.camera);
			std::vector<Color> pixels(width * height);
			auto path = display.present(scene.draws, scene.camera, scene.background, pixels);
			if (gpu && path != RasterPath::gpu) throw std::runtime_error("GPU fallback");
			return std::ranges::equal(pixels, frame.pixels()) ? 0 : 1;
		}
		display.present(scene.draws, scene.camera, scene.background);
		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return 0;
			if (event.type != SDL_EVENT_KEY_DOWN) continue;
			if (duel) {
				if (event.key.key == SDLK_ESCAPE) return 0;
				if (event.key.key != SDLK_RETURN || event.key.repeat || duel->busy(time)) continue;
				if (duel->finished()) duel.reset();
				else duel->act(time);
				continue;
			}
			if (menu.screen != Screen::Field || event.key.key == SDLK_I) {
				moves.clear();
				if (!event.key.repeat) navigate(menu, bag, event.key.key);
				continue;
			}
			if (event.key.key == SDLK_ESCAPE) return 0;
			if (moves.size() >= 2) continue;
			switch (event.key.key) {
			case SDLK_UP: moves.push_back(Direction::North); break;
			case SDLK_DOWN: moves.push_back(Direction::South); break;
			case SDLK_LEFT: moves.push_back(Direction::West); break;
			case SDLK_RIGHT: moves.push_back(Direction::East); break;
			}
		}
		std::this_thread::sleep_until(now + std::chrono::milliseconds(8));
	}
} catch (const GpuUnavailable& error) {
	std::cerr << error.what() << '\n';
	return 77;
} catch (const std::exception& error) {
	std::cerr << error.what() << '\n';
	return 1;
}
