#pragma once

#include "field/meadow.hpp"
#include "presentation/settings.hpp"

namespace reborn::presentation {
struct Scene {
	engine::render::Camera camera;
	std::vector<engine::render::Draw> draws;
	engine::render::Color background{17, 43, 61};
};

enum class Figure { Traveler, Keeper, Lookout };
// Screen-facing sprite with a palette and scale for staging on the field or in a duel.
engine::render::Sprite figure(Figure, int scale);

// Render between two committed cells. Only the player and camera interpolate.
Scene sample(field::Cell previous, const field::Meadow& current, const Viewport& view,
             std::chrono::nanoseconds elapsed, bool reduced_motion);

// Coordinates use world pixels. Draws borrow immutable textures with static lifetime.
Scene compose(const field::Meadow&, int width, int height);
}

// Compatibility for one release.
namespace reborn::field {
using presentation::Scene;
using presentation::compose;
}
