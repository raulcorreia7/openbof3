#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3::assets::import {

// External pack overlays may retime a show step and point it at another declared frame inside a
// canonically decodable area animation; every other stored byte stays identical.
[[nodiscard]] bool ValidFieldAnimation(std::span<const byte> original, std::span<const byte> candidate) noexcept;

} // namespace bof3::assets::import
