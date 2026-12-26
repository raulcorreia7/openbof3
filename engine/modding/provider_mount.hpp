#pragma once

// Dynamic C11 Asset Provider mount bridge (sdk/abi/mount_provider.h -> io::Mount).
// Allows optional legacy disc decoders or custom archive plugins to mount symmetrically
// alongside directories and .zip packs inside io::AsyncVFS.

#include <engine/core/dynlib.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs_mount.hpp>

#include <contract/mount_provider.h>
#include <memory>

namespace modding {

struct LoadedProviderInfo {
    core::Str provider_id{};
    core::u32 abi_version = 0u;
    bool probed = false;
};

// Inspects a mount-provider shared library and runs its probe(source_path) callback without mounting.
[[nodiscard]] core::Expected<LoadedProviderInfo, core::Str> ProbeMountProvider(core::StrView library_path,
                                                                               core::StrView source_path);

// Loads a mount-provider shared library, validates SdkMountProviderApi, probes and mounts
// source_path, and returns an owning io::Mount that unmounts before dlclose on destruction.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, core::Str>
LoadMountProvider(core::StrView library_path, core::StrView source_path, const void* host_services = nullptr);

} // namespace modding
