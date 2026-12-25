#pragma once

#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/world/world_map_controller.hpp>

namespace bof3::worldmap {

struct WorldMapRenderStats {
    field::AreaPresentStats terrain_stats{};
    ::core::usize route_dot_sprites = 0u;
    ::core::usize pin_sprites = 0u;
    bool question_mark_drawn = false;
};

[[nodiscard]] WorldMapRenderStats RenderWorldMap(const WorldMapController& controller, field::AreaPresenter& presenter,
                                                 overlays::PsxPrimEmitter& emitter,
                                                 const field::AreaPresentOptions& options = {});

} // namespace bof3::worldmap
