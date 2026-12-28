#include <engine/core/vfs/path.hpp>
#include <engine/platform/fs/writable_directory.hpp>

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

core::Expected<std::shared_ptr<WritableDirectory>, VfsError>
WritableDirectory::OpenRoot(const std::filesystem::path& root, WritableLimits limits) {
    auto opened = backend::OpenRoot(root, backend::RootAccess::Write);
    if (!opened) return std::unexpected(opened.error());
    return std::shared_ptr<WritableDirectory>(
        new WritableDirectory(std::make_unique<State>(std::move(*opened)), limits));
}

WritableDirectory::WritableDirectory(std::unique_ptr<State> root, WritableLimits limits) noexcept
    : m_state(std::move(root)), m_limits(limits) {}

WritableDirectory::~WritableDirectory() = default;

core::Expected<io::EntryInfo, VfsError> WritableDirectory::Stat(core::StrView path) const {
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

core::Expected<std::unique_ptr<io::ByteSource>, VfsError> WritableDirectory::Open(core::StrView path) const {
    const auto canonical = io::NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    auto source = backend::OpenRelative(m_state->root, *canonical);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() > m_limits.max_file_size) return std::unexpected(VfsError::TooLarge);
    return source;
}

core::Expected<std::vector<io::DirEntry>, VfsError> WritableDirectory::List(core::StrView directory) const {
    core::Str canonical;
    if (!directory.empty()) {
        const auto normalized = io::NormalizePath(directory);
        if (!normalized) return std::unexpected(VfsError::InvalidPath);
        canonical = *normalized;
    }
    auto opened = backend::OpenDirectory(m_state->root, canonical);
    if (!opened) return std::unexpected(opened.error());
    std::vector<io::DirEntry> entries;
    const auto walked = backend::ForEachEntry(
        *opened, [&](core::StrView name, const backend::EntryStatus& status) -> core::Expected<void, VfsError> {
            const bool kept =
                !status.reparse && (status.regular || status.directory) && io::NormalizePath(name) == name;
            if (kept) entries.push_back({core::Str(name), status.directory});
            return {};
        });
    if (!walked) return std::unexpected(walked.error());
    std::ranges::sort(entries);
    return entries;
}

core::Expected<void, VfsError> WritableDirectory::Replace(core::StrView path, core::ByteSpan bytes) const {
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

core::Expected<void, VfsError> WritableDirectory::Remove(core::StrView path) const {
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
