#pragma once

#include <foundation/io/vfs/mount.hpp>

#include <compare>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace foundation::io {

struct path_alias {
    std::string logical;
    std::string canonical;
    auto operator<=>(const path_alias&) const = default;
};

// Wraps a mount with validated logical -> canonical aliases. Exact paths in provider resolve before
// aliases, and aliases target entries within provider so overriding one path in a higher layer never
// affects siblings sharing canonical bytes. Fails with invalid_path for bad names, ambiguous for
// duplicate logical names or file/directory conflicts, and corrupt for cycles or invalid targets.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error>
make_aliased_mount(std::shared_ptr<const mount> provider, std::vector<path_alias> aliases);

} // namespace foundation::io
