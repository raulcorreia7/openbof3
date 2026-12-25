#pragma once

#include <engine/core/vfs/vfs_error.hpp>
#include <engine/core/vfs/vfs_mount.hpp>

#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io::detail {

template <class Add> std::expected<void, VfsError> CollectFiles(const Mount& provider, std::string_view root, Add add) {
    std::vector<std::string> pending;
    pending.emplace_back(root);
    while (!pending.empty()) {
        auto directory = std::move(pending.back());
        pending.pop_back();
        auto entries = provider.List(directory);
        if (!entries) {
            if (directory != root && entries.error() == VfsError::NotFound) return std::unexpected(VfsError::Io);
            return std::unexpected(entries.error());
        }
        for (auto& entry : *entries) {
            auto path = directory.empty() ? std::move(entry.name) : directory + '/' + entry.name;
            if (entry.directory)
                pending.push_back(std::move(path));
            else
                add(std::move(path));
        }
    }
    return {};
}

} // namespace io::detail
