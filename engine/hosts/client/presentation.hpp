#pragma once

#include <engine/core/types.hpp>

namespace engine::client {

// Final screen presentation filter; sprite and UI batches keep their own sampling.
enum class PresentationFilter : u8 {
    Nearest,
    Linear,
    Sharp,
    Cubic,
    Crt,
    Scale2x,
};

} // namespace engine::client
