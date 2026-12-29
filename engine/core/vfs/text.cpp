#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/overlay.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>

using namespace core;

namespace io {
namespace {

core::Expected<core::Str, VfsError> ReadTextFile(u64 size, usize max_bytes, auto open) {
    core::Str text;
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

core::Expected<core::Str, VfsError> ReadText(const Mount& files, core::StrView path, usize max_bytes) {
    const auto entry = files.Stat(path);
    if (!entry) return std::unexpected(entry.error());
    if (entry->directory) return std::unexpected(VfsError::InvalidPath);
    return ReadTextFile(entry->size, max_bytes, [&] { return files.Open(path); });
}

core::Expected<core::Str, VfsError> ReadText(const Vfs& files, core::StrView path, usize max_bytes) {
    const auto selected = files.SelectFile(path);
    if (!selected) return std::unexpected(selected.error());
    return ReadTextFile(selected->size(), max_bytes, [&] { return selected->Open(); });
}

} // namespace io
