#pragma once

#include <engine/client/hd2d_post.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/core/random/rng.hpp>

namespace client {

struct ClientCoreServices {
    core::memory::MemoryContext memory{};
    core::JobSystem jobs{0u};
    io::AsyncVFS vfs{jobs};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{0xB0F3'0001ULL};
};

struct ClientCleanRoomServices {
    Hd2dPostConfig post_config{};
};

} // namespace client
