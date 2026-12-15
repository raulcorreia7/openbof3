#pragma once

#include <engine/core/types.hpp>

#include <array>
#include <utility>
#include <vector>

namespace bof3 {
using namespace engine::types;

// Coordinates in field units, y up. Corners follow atlas order TL, TR, BL, BR.
struct MapQuad {
    std::array<Vec3, 4> vertices{};
    u32 texture = 0;
};

struct TileAnimation {
    u32 slot = 0, period = 0;
    std::vector<std::pair<u32, u32>> frames; // Last inclusive tick and atlas slot.
    u16 gate = 0x4001;
};

} // namespace bof3
