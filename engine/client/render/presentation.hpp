#pragma once

#include <engine/core/math.hpp>

namespace client {

using core::u8;

// Final screen presentation filter; sprite and UI batches keep their own sampling.
enum class PresentationFilter : u8 {
    Nearest,
    Linear,
    Sharp,
    Cubic,
    Crt,
    Scale2x,
};

} // namespace client
