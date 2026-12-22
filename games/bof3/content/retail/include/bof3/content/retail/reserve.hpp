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

bool IsReserve(std::span<const std::byte> bytes);
Reserve ParseReserve(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeReserve(Reserve reserve);

} // namespace bof3::retail
