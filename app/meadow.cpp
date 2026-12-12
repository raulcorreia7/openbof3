#include "presentation/meadow.hpp"
#include <engine/render_presenter.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <iostream>

using namespace reborn::field;
using reborn::presentation::compose;
using namespace engine::render;

int main(int argc, char** argv) try {
	bool gpu = false, verify = false;
	for (int i = 1; i < argc; ++i) {
		const std::string_view flag(argv[i]);
		if (flag == "--gpu") gpu = true;
		else if (flag == "--verify") verify = true;
		else throw std::invalid_argument("reborn_meadow [--gpu] [--verify]");
	}
	constexpr int width = 512, height = 288;
	const auto mode = !gpu ? Presentation::software : verify ? Presentation::offscreen_gpu : Presentation::gpu;
	Presenter display(width, height, "Meadow", mode);
	Meadow meadow;
	for (;;) {
		const auto scene = compose(meadow, width, height);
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
		if (!SDL_WaitEvent(&event)) throw std::runtime_error(SDL_GetError());
		if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return 0;
		if (event.type != SDL_EVENT_KEY_DOWN) continue;
		switch (event.key.key) {
		case SDLK_ESCAPE: return 0;
		case SDLK_UP: meadow.walk(Direction::North); break;
		case SDLK_DOWN: meadow.walk(Direction::South); break;
		case SDLK_LEFT: meadow.walk(Direction::West); break;
		case SDLK_RIGHT: meadow.walk(Direction::East); break;
		}
	}
} catch (const GpuUnavailable& error) {
	std::cerr << error.what() << '\n';
	return 77;
} catch (const std::exception& error) {
	std::cerr << error.what() << '\n';
	return 1;
}
