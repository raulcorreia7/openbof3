#pragma once

#include <engine/client/render/hd2d_post.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/context.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/vfs/async_vfs.hpp>

namespace client {

struct ClientCoreServices {
    core::memory::MemoryContext memory{};
    core::JobSystem jobs{0u};
    io::AsyncVFS vfs{jobs};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{0x4F42'4631ULL};
};

struct ClientCleanRoomServices {
    Hd2dPostConfig post_config{};
};

} // namespace client
