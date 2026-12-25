#pragma once

#include <engine/sim/host_bridge.hpp>

namespace bof3 {
struct WorldMapContent {
    struct Landmark {
        ::core::usize area;
        sim::RenderImage caption;
        std::vector<::core::u32> guide;
        ::core::usize spot = 0;
        ::core::Vec2 position{};
    };
    struct Region {
        ::core::usize area;
        ::core::usize title;
        sim::RenderImage marker;
        std::vector<Landmark> landmarks;
    };
    std::vector<Region> regions;
};
} // namespace bof3
