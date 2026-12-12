#pragma once

#include <bof3/content/campaign.hpp>
#include <engine/canvas.hpp>

#include "game/crest.hpp"
#include "game/game.hpp"

namespace reborn {

void draw_scene(engine::Canvas& canvas, const bof3::Campaign& campaign, const State& state,
                unsigned frame, bool detailed, const Crest* crest = nullptr);

}
