#pragma once

#include <cstddef>
#include <cstdint>

namespace bof3::legacy {
// US regional overlays store (destination, sprite slot) pairs before the portal
// segments. Fishing coordinates between those two tables vary by region.
// Land maps also have a location guide immediately after the field header.
struct RegionLayout {
    std::size_t area, title;
    std::uint16_t actor;
    std::size_t labels, fishing, guides;
};

inline constexpr RegionLayout regions[]{{16, 4, 15, 9, 3, 9},   {33, 4, 15, 6, 3, 6},    {45, 2, 59, 10, 3, 11},
                                        {65, 2, 83, 11, 2, 11}, {87, 0, 342, 10, 3, 10}, {88, 0, 343, 7, 3, 7},
                                        {115, 0, 455, 5, 2, 5}, {121, 0, 344, 4, 1, 0},  {104, 5, 344, 1, 0, 0},
                                        {151, 0, 465, 7, 1, 7}, {152, 0, 465, 3, 1, 3}};

} // namespace bof3::legacy
