#include <foundation/host/files.hpp>
#include <foundation/io/source.hpp>
#include <foundation/paths/utf8.hpp>

#include "backend.hpp"

#include <stdexcept>
#include <system_error>

namespace foundation::host {

std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> backend::open_relative(const directory_handle& root,
                                                                                      std::string_view path) {
    const auto [parent, name] = split(path);
    if (parent.empty()) return open_file(root, name);
    auto directory = open_directory(root, parent);
    if (!directory) return std::unexpected(directory.error());
    return open_file(*directory, name);
}

std::string read_file(const std::filesystem::path& path, types::usize limit) {
    auto source = open_file_source(path);
    if (!source) {
        auto error = std::errc::io_error;
        if (source.error() == io::vfs_error::not_found) error = std::errc::no_such_file_or_directory;
        if (source.error() == io::vfs_error::denied) error = std::errc::permission_denied;
        throw std::system_error(std::make_error_code(error), paths::path_to_utf8(path));
    }
    const auto size = (*source)->size();
    if (size > limit) throw std::runtime_error("Expected a bounded regular file");
    std::string bytes(static_cast<types::usize>(size), '\0');
    if (!io::read_exact(**source, 0, std::as_writable_bytes(std::span(bytes))))
        throw std::runtime_error("File truncated during read");
    return bytes;
}

} // namespace foundation::host
