#include <foundation/host/writable_directory.hpp>
#include <foundation/io/path.hpp>

#include "backend.hpp"

#include <algorithm>
#include <atomic>
#include <string>
#include <utility>

using namespace foundation::types;

namespace foundation::host {
using io::vfs_error;

struct writable_directory::state {
    explicit state(backend::directory_handle opened) noexcept : root(std::move(opened)) {}
    backend::directory_handle root;
    std::atomic<u64> temporary_sequence{0};
};

std::expected<std::shared_ptr<writable_directory>, vfs_error>
writable_directory::open_root(const std::filesystem::path& root, writable_limits limits) {
    auto opened = backend::open_root(root, backend::root_access::write);
    if (!opened) return std::unexpected(opened.error());
    return std::shared_ptr<writable_directory>(
        new writable_directory(std::make_unique<state>(std::move(*opened)), limits));
}

writable_directory::writable_directory(std::unique_ptr<state> root, writable_limits limits) noexcept
    : state_(std::move(root)), limits_(limits) {}

writable_directory::~writable_directory() = default;

std::expected<io::entry_info, vfs_error> writable_directory::stat(std::string_view path) const {
    const auto [parent_path, name] = backend::split(path);
    const auto parent = backend::open_directory(state_->root, parent_path);
    if (!parent) return std::unexpected(parent.error());
    const auto status = backend::stat_entry(*parent, name);
    if (!status) return std::unexpected(status.error());
    if (status->reparse) return std::unexpected(vfs_error::denied);
    if (status->directory) return io::entry_info{0, true};
    if (status->regular) return io::entry_info{status->size, false};
    return std::unexpected(vfs_error::denied);
}

std::expected<std::unique_ptr<io::byte_source>, vfs_error> writable_directory::open(std::string_view path) const {
    auto source = backend::open_relative(state_->root, path);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() > limits_.max_file_size) return std::unexpected(vfs_error::too_large);
    return source;
}

std::expected<std::vector<io::dir_entry>, vfs_error> writable_directory::list(std::string_view directory) const {
    auto opened = backend::open_directory(state_->root, directory);
    if (!opened) return std::unexpected(opened.error());
    std::vector<io::dir_entry> entries;
    const auto walked = backend::for_each_entry(
        *opened, [&](std::string_view name, const backend::entry_status& status) -> std::expected<void, vfs_error> {
            const bool kept =
                !status.reparse && (status.regular || status.directory) && io::normalize_path(name) == name;
            if (kept) entries.push_back({std::string(name), status.directory});
            return {};
        });
    if (!walked) return std::unexpected(walked.error());
    std::ranges::sort(entries);
    return entries;
}

std::expected<void, vfs_error> writable_directory::replace(std::string_view path,
                                                           std::span<const std::byte> bytes) const {
    const auto canonical = io::normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);
    if (bytes.size() > limits_.max_file_size) return std::unexpected(vfs_error::too_large);
    const auto [parent_path, name] = backend::split(*canonical);
    auto parent = backend::open_directory(state_->root, parent_path, true);
    if (!parent) return std::unexpected(parent.error());

    const auto sequence = state_->temporary_sequence.fetch_add(1, std::memory_order_relaxed);
    const auto instance = static_cast<u64>(reinterpret_cast<uptr>(state_.get()));
    const auto temporary = backend::temporary_name(name, instance, sequence);
    auto result = backend::replace_file_contents(*parent, name, temporary, bytes);
    if (!result) return result;
    if (!backend::flush_directory(*parent)) return std::unexpected(vfs_error::unsynced);
    return {};
}

std::expected<void, vfs_error> writable_directory::remove(std::string_view path) const {
    const auto canonical = io::normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);
    const auto [parent_path, name] = backend::split(*canonical);
    auto parent = backend::open_directory(state_->root, parent_path);
    if (!parent) return std::unexpected(parent.error());
    const auto removed = backend::remove_entry(*parent, name);
    if (!removed) return std::unexpected(removed.error());
    if (!backend::flush_directory(*parent)) return std::unexpected(vfs_error::unsynced);
    return {};
}

} // namespace foundation::host
