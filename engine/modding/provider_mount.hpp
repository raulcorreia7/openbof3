#pragma once

// Dynamic C11 Asset Provider mount bridge (sdk/abi/mount_provider.h -> io::Mount).
// Allows optional legacy disc decoders or custom archive plugins to mount symmetrically
// alongside directories and .zip packs inside io::AsyncVFS.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/platform/dynlib.hpp>

#include <contract/mount_provider.h>
#include <memory>
#include <vector>

namespace modding {

struct LoadedProviderInfo {
    core::Str provider_id{};
    core::u32 abi_version = 0u;
    bool probed = false;
};

struct DecodedProviderAsset {
    core::Str format_id{};
    core::u32 width = 0u;
    core::u32 height = 0u;
    core::u32 channels = 0u;
    core::u32 sample_rate = 0u;
    std::vector<core::byte> payload{};
};

// Inspects a mount-provider shared library and runs its probe(source_path) callback without mounting.
[[nodiscard]] core::Expected<LoadedProviderInfo, core::Str> ProbeMountProvider(core::StrView library_path,
                                                                               core::StrView source_path);

// Loads a mount-provider shared library, validates SdkMountProviderApi, probes and mounts
// source_path, and returns an owning io::Mount that unmounts before dlclose on destruction.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, core::Str>
LoadMountProvider(core::StrView library_path, core::StrView source_path, const void* host_services = nullptr);

// Invokes a provider's optional C11 decode_asset callback and copies the decoded payload before freeing it.
[[nodiscard]] core::Expected<DecodedProviderAsset, core::Str>
DecodeWithMountProvider(core::StrView library_path, core::StrView format_id, core::ByteSpan raw);

// Wraps an in-process SdkMountProviderApi table with full v1 prefix-size and capability validation.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, core::Str>
MountFromProviderApi(const SdkMountProviderApi* api, core::StrView source_path, const void* host_services = nullptr);

// Invokes an in-process provider's optional decode_asset callback with prefix-size validation.
[[nodiscard]] core::Expected<DecodedProviderAsset, core::Str>
DecodeWithProviderApi(const SdkMountProviderApi* api, core::StrView format_id, core::ByteSpan raw);

} // namespace modding
