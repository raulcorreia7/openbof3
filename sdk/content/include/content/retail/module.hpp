#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct ModuleImage {
    const std::uint32_t id;
    const std::vector<std::byte> body;
};

ModuleImage parse_module(std::span<const std::byte> bytes);
std::vector<std::byte> encode_module(const ModuleImage& image);

} // namespace content::retail
