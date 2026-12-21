#pragma once

#include <foundation/base/scalars.hpp>

#include <array>

namespace bof3::legacy::field {

using foundation::scalars::u32;
using foundation::scalars::u8;

inline constexpr u32 first_area_module = 52;
inline constexpr u32 area_count = 200;

struct Record {
    u8 size;
    u8 position;
    bool scene;
    bool facing;
};

// GAME + 0x32c44 selects a record by the high nibble of its opcode.
inline constexpr std::array<Record, 15> actor_records = {{
    {17, 6, true, true},
    {16, 6, true, true},
    {19, 6, true, true},
    {18, 6, true, true},
    {17, 6, true, true},
    {18, 5, true, true},
    {16, 4, false, true},
    {17, 5, true, true},
    {12, 4, true, true},
    {13, 4, true, true},
    {14, 1, false, true},
    {14, 1, false, true},
    {2, 0, false, false},
    {4, 0, false, false},
    {7, 2, false, false},
}};

// Branch tests, switch labels and delimiters are immutable.
inline constexpr std::array<u8, 16> control_sizes = {3, 3, 0, 0, 2, 1, 2, 1, 1, 2, 1, 0, 0, 1, 1, 1};

} // namespace bof3::legacy::field
