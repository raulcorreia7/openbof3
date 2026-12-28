#include <engine/core/fs/writable_directory.hpp>
#include <engine/core/vfs/path.hpp>

#include "backend.hpp"

#include <algorithm>
#include <atomic>
#include <string>
#include <utility>

using namespace core;

namespace platform {
using io::VfsError;

struct WritableDirectory::State {
    explicit State(backend::directory_handle opened) noexcept : root(std::move(opened)) {}
    backend::directory_handle root;
    std::atomic<u64> temporary_sequence{0};
};

std::expected<std::shared_ptr<WritableDirectory>, VfsError>
WritableDirectory::OpenRoot(const std::filesystem::path& root, WritableLimits limits) {
    auto opened = backend::OpenRoot(root, backend::RootAccess::Write);
    if (!opened) return std::unexpected(opened.error());
    return std::shared_ptr<WritableDirectory>(
        new WritableDirectory(std::make_unique<State>(std::move(*opened)), limits));
}

WritableDirectory::WritableDirectory(std::unique_ptr<State> root, WritableLimits limits) noexcept
    : m_state(std::move(root)), m_limits(limits) {}

WritableDirectory::~WritableDirectory() = default;

std::expected<io::EntryInfo, VfsError> WritableDirectory::Stat(std::string_view path) const {
    const auto canonical = io::NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    const auto [parent_path, name] = backend::Split(*canonical);
    const auto parent = backend::OpenDirectory(m_state->root, parent_path);
    if (!parent) return std::unexpected(parent.error());
    const auto status = backend::StatEntry(*parent, name);
    if (!status) return std::unexpected(status.error());
    if (status->reparse) return std::unexpected(VfsError::Denied);
    if (status->directory) return io::EntryInfo{0, true};
    if (status->regular) return io::EntryInfo{status->size, false};
    return std::unexpected(VfsError::Denied);
}

std::expected<std::unique_ptr<io::ByteSource>, VfsError> WritableDirectory::Open(std::string_view path) const {
    const auto canonical = io::NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    auto source = backend::OpenRelative(m_state->root, *canonical);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() > m_limits.max_file_size) return std::unexpected(VfsError::TooLarge);
    return source;
}

std::expected<std::vector<io::DirEntry>, VfsError> WritableDirectory::List(std::string_view directory) const {
    std::string canonical;
    if (!directory.empty()) {
        const auto normalized = io::NormalizePath(directory);
        if (!normalized) return std::unexpected(VfsError::InvalidPath);
        canonical = *normalized;
    }
    auto opened = backend::OpenDirectory(m_state->root, canonical);
    if (!opened) return std::unexpected(opened.error());
    std::vector<io::DirEntry> entries;
    const auto walked = backend::ForEachEntry(
        *opened, [&](std::string_view name, const backend::EntryStatus& status) -> std::expected<void, VfsError> {
            const bool kept =
                !status.reparse && (status.regular || status.directory) && io::NormalizePath(name) == name;
            if (kept) entries.push_back({std::string(name), status.directory});
            return {};
        });
    if (!walked) return std::unexpected(walked.error());
    std::ranges::sort(entries);
    return entries;
}

std::expected<void, VfsError> WritableDirectory::Replace(std::string_view path,
                                                         std::span<const std::byte> bytes) const {
    const auto canonical = io::NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    if (bytes.size() > m_limits.max_file_size) return std::unexpected(VfsError::TooLarge);
    const auto [parent_path, name] = backend::Split(*canonical);
    auto parent = backend::OpenDirectory(m_state->root, parent_path, true);
    if (!parent) return std::unexpected(parent.error());

    const auto sequence = m_state->temporary_sequence.fetch_add(1, std::memory_order_relaxed);
    const auto instance = static_cast<u64>(reinterpret_cast<uptr>(m_state.get()));
    const auto temporary = backend::TemporaryName(name, instance, sequence);
    auto result = backend::ReplaceFileContents(*parent, name, temporary, bytes);
    if (!result) return result;
    if (!backend::FlushDirectory(*parent)) return std::unexpected(VfsError::Unsynced);
    return {};
}

std::expected<void, VfsError> WritableDirectory::Remove(std::string_view path) const {
    const auto canonical = io::NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    const auto [parent_path, name] = backend::Split(*canonical);
    auto parent = backend::OpenDirectory(m_state->root, parent_path);
    if (!parent) return std::unexpected(parent.error());
    const auto removed = backend::RemoveEntry(*parent, name);
    if (!removed) return std::unexpected(removed.error());
    if (!backend::FlushDirectory(*parent)) return std::unexpected(VfsError::Unsynced);
    return {};
}

} // namespace platform
