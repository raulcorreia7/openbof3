#pragma once

#include <engine/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct Reserve {
    const usize size;
};

bool is_reserve(std::span<const std::byte> bytes);
Reserve parse_reserve(std::span<const std::byte> bytes);
std::vector<std::byte> encode_reserve(Reserve reserve);

} // namespace bof3::retail
