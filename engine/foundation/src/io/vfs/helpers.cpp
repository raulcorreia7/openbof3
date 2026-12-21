#include <foundation/io/vfs/mount.hpp>
#include <foundation/io/vfs/overlay.hpp>
#include <foundation/io/vfs/text.hpp>

#include "internal.hpp"

#include <algorithm>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace foundation::scalars;

namespace foundation::io {
namespace {

std::expected<std::string, vfs_error> read_text_file(u64 size, usize max_bytes, auto open) {
    std::string text;
    if (size > max_bytes || size > text.max_size()) return std::unexpected(vfs_error::too_large);
    auto input = open();
    // An optional file may be absent, but it may not disappear mid-load.
    if (!input) return std::unexpected(input.error() == vfs_error::not_found ? vfs_error::io : input.error());
    if ((*input)->size() != size) return std::unexpected(vfs_error::io);
    text.resize(static_cast<usize>(size));
    if (!text.empty() && !read_exact(**input, 0, std::as_writable_bytes(std::span(text))))
        return std::unexpected(vfs_error::io);
    return text;
}

} // namespace

std::expected<std::vector<std::string>, vfs_error> mount::list_files(std::string_view directory) const {
    std::vector<std::string> files;
    const auto result =
        detail::collect_files(*this, directory, [&](std::string path) { files.push_back(std::move(path)); });
    if (!result) return std::unexpected(result.error());
    std::ranges::sort(files);
    return files;
}

std::expected<std::string, vfs_error> read_text(const mount& files, std::string_view path, usize max_bytes) {
    const auto entry = files.stat(path);
    if (!entry) return std::unexpected(entry.error());
    if (entry->directory) return std::unexpected(vfs_error::invalid_path);
    return read_text_file(entry->size, max_bytes, [&] { return files.open(path); });
}

std::expected<std::string, vfs_error> read_text(const vfs& files, std::string_view path, usize max_bytes) {
    const auto selected = files.select_file(path);
    if (!selected) return std::unexpected(selected.error());
    return read_text_file(selected->size(), max_bytes, [&] { return selected->open(); });
}

} // namespace foundation::io
