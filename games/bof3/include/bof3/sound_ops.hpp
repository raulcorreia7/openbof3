#pragma once

#include <bof3/types.hpp>

namespace bof3::sound_ops {

using QuitSpuFn = void (*)();

// Shuts down the SPU subsystem via the supplied backend callback.
inline void quit_spu(QuitSpuFn spu_quit) {
    spu_quit();
}

} // namespace bof3::sound_ops
