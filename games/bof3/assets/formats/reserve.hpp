#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::usize;
struct Reserve {
    const usize size;
};

bool IsReserve(std::span<const std::byte> bytes);
Reserve ParseReserve(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeReserve(Reserve reserve);

} // namespace bof3::assets::formats
