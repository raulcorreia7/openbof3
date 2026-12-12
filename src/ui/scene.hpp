#pragma once

#include <content/campaign.hpp>
#include <engine/canvas.hpp>

#include "game/crest.hpp"
#include "game/game.hpp"

namespace reborn::ui {

// Draw the current chapter and actors without advancing the simulation.
void draw_scene(engine::Canvas& canvas, const content::data::Campaign& campaign, const State& state,
                unsigned frame, bool detailed, const Crest* crest = nullptr);

}

// Compatibility for one release.
namespace reborn { using ui::draw_scene; }
