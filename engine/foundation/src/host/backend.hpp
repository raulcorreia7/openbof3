#pragma once

#include <foundation/host/directory_mount.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The platform half of the directory mount, implemented once per host system.
namespace foundation::host::backend {

class root; // an open mount root
struct root_deleter {
    void operator()(root* opened) const noexcept;
};
using root_ptr = std::unique_ptr<root, root_deleter>;

[[nodiscard]] std::expected<root_ptr, io::vfs_error> open_root(const std::filesystem::path& path);
// The relative '/'-separated spelling of every regular file below the root, skipping links;
// past a limit, too_large.
[[nodiscard]] std::expected<std::vector<std::string>, io::vfs_error> scan(const root& opened,
                                                                          const directory_limits& limits);
// Opens a file by the spelling scan() reported without following any link on the way.
[[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file(const root& opened,
                                                                                       std::string_view spelling);

} // namespace foundation::host::backend
