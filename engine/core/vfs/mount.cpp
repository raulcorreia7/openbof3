#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/source.hpp>

#include "walk.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io {

core::Expected<void, VfsError> Mount::WithFile(core::StrView path, FileVisitor visit) const {
    return Open(path).and_then([visit](const auto& file) { return visit(*file); });
}

core::Expected<std::vector<core::Str>, VfsError> Mount::ListFiles(core::StrView directory) const {
    std::vector<core::Str> files;
    const auto result =
        detail::CollectFiles(*this, directory, [&](core::Str path) { files.push_back(std::move(path)); });
    if (!result) return std::unexpected(result.error());
    std::ranges::sort(files);
    return files;
}

} // namespace io
