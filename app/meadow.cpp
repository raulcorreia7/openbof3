#include "presentation/meadow.hpp"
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

int main(int argc, char** argv) try {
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
	using Clock = std::chrono::steady_clock;
	engine::FixedStepClock clock(step_time);
	auto last = Clock::now();
	auto previous = meadow.player;
	std::deque<Direction> moves;
	for (;;) {
		const auto now = Clock::now();
		auto ticks = clock.advance(now - last);
		last = now;
		while (ticks > 0) {
			previous = meadow.player;
			if (moves.empty()) break;
			meadow.walk(moves.front());
			moves.pop_front();
			--ticks;
		}
		const auto scene = sample(previous, meadow, view, clock.remainder(), settings.reduced_motion);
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
