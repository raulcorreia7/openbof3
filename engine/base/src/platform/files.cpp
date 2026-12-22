#include <engine/base/io/source.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>

#include "backend.hpp"

#include <stdexcept>
#include <system_error>

namespace platform {

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> backend::OpenRelative(const directory_handle& root,
                                                                                   std::string_view path) {
    const auto [parent, name] = Split(path);
    if (parent.empty()) return OpenFile(root, name);
    auto directory = OpenDirectory(root, parent);
    if (!directory) return std::unexpected(directory.error());
    return OpenFile(*directory, name);
}

std::string ReadFile(const std::filesystem::path& path, core::usize limit) {
    auto source = OpenFileSource(path);
    if (!source) {
        auto error = std::errc::io_error;
        if (source.error() == io::VfsError::NotFound) error = std::errc::no_such_file_or_directory;
        if (source.error() == io::VfsError::Denied) error = std::errc::permission_denied;
        throw std::system_error(std::make_error_code(error), core::PathToUtf8(path));
    }
    const auto size = (*source)->size();
    if (size > limit) throw std::runtime_error("Expected a bounded regular file");
    std::string bytes(static_cast<core::usize>(size), '\0');
    if (!io::ReadExact(**source, 0, std::as_writable_bytes(std::span(bytes))))
        throw std::runtime_error("File truncated during read");
    return bytes;
}

} // namespace platform
