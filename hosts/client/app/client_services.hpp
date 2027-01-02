#pragma once

#include <engine/client/render/hd2d_post.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/context.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>

namespace sim {
class GameHost;
}

namespace client {

struct Options;

// A disc belongs to the session. Changes to mutable layers must still be planned against it, including
// total conversions that temporarily hide providers.
class ClientMounts {
public:
    [[nodiscard]] io::Vfs Open(io::AsyncVFS& vfs, const Options& options);
    [[nodiscard]] core::Expected<void, core::Str> Reload(io::AsyncVFS& vfs, sim::GameHost& host,
                                                         const Options& options);

private:
    struct Layers {
        modding::StagedMountStack staged{};
        modding::ScriptPacks scripts{};
    };

    [[nodiscard]] core::Expected<Layers, core::Str> Stage(const Options& options) const;
    [[nodiscard]] io::Vfs Publish(io::AsyncVFS& vfs, Layers& layers);

    std::vector<modding::MountStageInput> m_disc;
    std::vector<io::Vfs::mount_id> m_mount_ids;
    Layers m_active{};
};

struct ClientCoreServices {
    core::memory::MemoryContext memory{};
    core::JobSystem jobs{0u};
    io::AsyncVFS vfs{jobs};
    ClientMounts mounts{};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{0x4F42'4631ULL};
};

struct ClientCleanRoomServices {
    Hd2dPostConfig post_config{};
};

} // namespace client
