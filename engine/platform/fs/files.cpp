#include <engine/core/utf8.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/system_fonts.hpp>

#include "backend.hpp"

#include <stdexcept>
#include <system_error>
#include <utility>

namespace platform {
namespace backend {
namespace {

template <class Access>
auto AccessRelative(const directory_handle& root, core::StrView path, Access access) -> decltype(access(root, path)) {
    if (path.empty() || path.front() == '/') return std::unexpected(io::VfsError::Denied);
    const auto [parent, name] = Split(path);
    if (parent.empty()) return access(root, name);
    auto directory = OpenDirectory(root, parent);
    if (!directory) return std::unexpected(directory.error());
    return access(*directory, name);
}

} // namespace

core::Expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenRelative(const directory_handle& root,
                                                                           core::StrView path) {
    return AccessRelative(root, path, OpenFile);
}

core::Expected<void, io::VfsError> WithRelativeFile(const directory_handle& root, core::StrView path,
                                                    io::Mount::FileVisitor visit) {
    return AccessRelative(root, path, [visit](const directory_handle& parent, core::StrView name) {
        return WithFile(parent, name, visit);
    });
}

} // namespace backend

core::Str ReadFile(const std::filesystem::path& path, core::usize limit) {
    auto source = OpenFileSource(path);
    if (!source) {
        auto error = std::errc::io_error;
        if (source.error() == io::VfsError::NotFound) error = std::errc::no_such_file_or_directory;
        if (source.error() == io::VfsError::Denied) error = std::errc::permission_denied;
        throw std::system_error(std::make_error_code(error), core::PathToUtf8(path));
    }
    const auto size = (*source)->size();
    if (size > limit) throw std::runtime_error("Expected a bounded regular file");
    core::Str bytes(static_cast<core::usize>(size), '\0');
    if (!io::ReadExact(**source, 0, std::as_writable_bytes(std::span(bytes))))
        throw std::runtime_error("File truncated during read");
    return bytes;
}

std::shared_ptr<const std::vector<core::byte>> ReadFontBytes(core::StrView name) {
    auto source = OpenFileSource(core::PathFromUtf8(name));
    if (!source || !(*source)->size() || !std::in_range<core::usize>((*source)->size())) return {};
    auto bytes = std::make_shared<std::vector<core::byte>>(static_cast<core::usize>((*source)->size()));
    if (!io::ReadExact(**source, 0, *bytes)) return {};
    return bytes;
}

} // namespace platform
