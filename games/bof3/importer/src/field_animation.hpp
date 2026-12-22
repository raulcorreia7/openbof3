#pragma once

#include <bof3/types.hpp>

#include <span>

namespace bof3::importer {

// Studio may retime a show step and point it at another declared frame inside a
// canonically decodable area animation; every other stored byte stays identical.
[[nodiscard]] bool valid_field_animation(std::span<const byte> original, std::span<const byte> candidate) noexcept;

} // namespace bof3::importer
