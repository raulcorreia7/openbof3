#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u32;
struct ModuleImage {
    const u32 id;
    const std::vector<std::byte> body;
};

ModuleImage ParseModule(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeModule(const ModuleImage& image);

} // namespace bof3::assets::formats
