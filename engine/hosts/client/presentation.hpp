#pragma once

#include <engine/base/math.hpp>

namespace client {

using namespace core;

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
