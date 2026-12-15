#pragma once

#include <engine/sim/host_bridge.hpp>

namespace bof3 {
struct WorldMapContent {
    struct Landmark {
        engine::types::usize area;
        engine::sim::RenderImage caption;
        std::vector<engine::types::u32> guide;
        engine::types::usize spot = 0;
        engine::types::Vec2 position{};
    };
    struct Region {
        engine::types::usize area;
        engine::types::usize title;
        engine::sim::RenderImage marker;
        std::vector<Landmark> landmarks;
    };
    std::vector<Region> regions;
};
} // namespace bof3
