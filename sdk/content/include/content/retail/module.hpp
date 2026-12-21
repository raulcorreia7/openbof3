#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct ModuleImage {
    const u32 id;
    const std::vector<std::byte> body;
};

ModuleImage parse_module(std::span<const std::byte> bytes);
std::vector<std::byte> encode_module(const ModuleImage& image);

} // namespace content::retail
