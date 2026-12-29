#pragma once

#include <bof3/render/scene/area_presenter.hpp>

namespace bof3::story {
class PsxPrimEmitter;
} // namespace bof3::story

namespace bof3::world {

class WorldMapController;

struct WorldMapRenderStats {
    field::AreaPresentStats terrain_stats{};
    ::core::usize route_dot_sprites = 0u;
    ::core::usize pin_sprites = 0u;
    ::core::usize sky_star_sprites = 0u;
    bool question_mark_drawn = false;
};

[[nodiscard]] WorldMapRenderStats RenderWorldMap(const WorldMapController& controller, field::AreaPresenter& presenter,
                                                 story::PsxPrimEmitter& emitter,
                                                 const field::AreaPresentOptions& options = {});

} // namespace bof3::world
