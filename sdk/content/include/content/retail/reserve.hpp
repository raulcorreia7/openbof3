#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

struct Reserve {
    const std::size_t size;
};

bool is_reserve(std::span<const std::byte> bytes);
Reserve parse_reserve(std::span<const std::byte> bytes);
std::vector<std::byte> encode_reserve(Reserve reserve);

} // namespace content::retail
