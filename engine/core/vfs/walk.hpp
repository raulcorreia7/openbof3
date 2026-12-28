#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/vfs/error.hpp>
#include <engine/core/vfs/mount.hpp>

#include <utility>
#include <vector>

namespace io::detail {

template <class Add> core::Expected<void, VfsError> CollectFiles(const Mount& provider, core::StrView root, Add add) {
    std::vector<core::Str> pending;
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
