#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct Reserve {
    const usize size;
};

bool is_reserve(std::span<const std::byte> bytes);
Reserve parse_reserve(std::span<const std::byte> bytes);
std::vector<std::byte> encode_reserve(Reserve reserve);

} // namespace content::retail
