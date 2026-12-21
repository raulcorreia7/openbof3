#pragma once

#include <foundation/io/vfs/error.hpp>
#include <foundation/io/vfs/mount.hpp>

#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace foundation::io::detail {

template <class Add>
std::expected<void, vfs_error> collect_files(const mount& provider, std::string_view root, Add add) {
    std::vector<std::string> pending;
    pending.emplace_back(root);
    while (!pending.empty()) {
        auto directory = std::move(pending.back());
        pending.pop_back();
        auto entries = provider.list(directory);
        if (!entries) {
            if (directory != root && entries.error() == vfs_error::not_found) return std::unexpected(vfs_error::io);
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

} // namespace foundation::io::detail
