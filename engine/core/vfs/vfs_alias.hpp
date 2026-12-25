#pragma once

#include <engine/core/vfs/vfs_mount.hpp>

#include <compare>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace io {

struct PathAlias {
    std::string logical;
    std::string canonical;
    auto operator<=>(const PathAlias&) const = default;
};

// Wraps a mount with validated logical -> canonical aliases. Exact paths in provider resolve before
// aliases, and aliases target entries within provider so overriding one path in a higher layer never
// affects siblings sharing canonical bytes. Fails with invalid_path for bad names, ambiguous for
// duplicate logical names or file/directory conflicts, and corrupt for cycles or invalid targets.
[[nodiscard]] std::expected<std::shared_ptr<const Mount>, VfsError>
MakeAliasedMount(std::shared_ptr<const Mount> provider, std::vector<PathAlias> aliases);

} // namespace io
