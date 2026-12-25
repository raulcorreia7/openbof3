#pragma once

#include <engine/core/io/vfs.hpp>
#include <engine/core/platform/directory_mount.hpp>
#include <engine/core/scalars.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <vector>

namespace platform {

// Transparently mounts any content root as a single read-only io::Mount:
// - Optical image (.cue, .bin, .iso, .img across 2048/2336/2352 sector strides) via MakeIsoMount
// - Archive (.zip, .pk4) via MakeZipMount
// - Extracted directory (case-insensitive, ";1"-stripped, with 2352 -> 2336 Mode-2 stream view
//   normalization)
// - Hybrid directory (optical image at base priority + loose files layered above it)
[[nodiscard]] std::expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeSourceMount(const std::filesystem::path& path, DirectoryLimits limits = {});

// Transparently mounts any content root directly into an existing io::Vfs. For hybrid folders,
// mounts the backing optical image at base_priority and the loose directory overlay at
// base_priority + 1 so loose files override image entries cleanly. Returns the added mount IDs.
[[nodiscard]] std::expected<std::vector<io::Vfs::mount_id>, io::VfsError>
MountSourceIntoVfs(io::Vfs& vfs, const std::filesystem::path& path, core::i32 base_priority = 0,
                   DirectoryLimits limits = {});

} // namespace platform
