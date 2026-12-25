#include <engine/core/vfs/vfs_mount.hpp>
#include <engine/core/vfs/vfs_overlay.hpp>
#include <engine/core/vfs/vfs_text.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>

using namespace core;

namespace io {
namespace {

std::expected<std::string, VfsError> ReadTextFile(u64 size, usize max_bytes, auto open) {
    std::string text;
    if (size > max_bytes || size > text.max_size()) return std::unexpected(VfsError::TooLarge);
    auto input = open();
    // An optional file may be absent, but it may not disappear mid-load.
    if (!input) return std::unexpected(input.error() == VfsError::NotFound ? VfsError::Io : input.error());
    if ((*input)->size() != size) return std::unexpected(VfsError::Io);
    text.resize(static_cast<usize>(size));
    if (!text.empty() && !ReadExact(**input, 0, std::as_writable_bytes(std::span(text))))
        return std::unexpected(VfsError::Io);
    return text;
}

} // namespace

std::expected<std::string, VfsError> ReadText(const Mount& files, std::string_view path, usize max_bytes) {
    const auto entry = files.Stat(path);
    if (!entry) return std::unexpected(entry.error());
    if (entry->directory) return std::unexpected(VfsError::InvalidPath);
    return ReadTextFile(entry->size, max_bytes, [&] { return files.Open(path); });
}

std::expected<std::string, VfsError> ReadText(const Vfs& files, std::string_view path, usize max_bytes) {
    const auto selected = files.SelectFile(path);
    if (!selected) return std::unexpected(selected.error());
    return ReadTextFile(selected->size(), max_bytes, [&] { return selected->Open(); });
}

} // namespace io
