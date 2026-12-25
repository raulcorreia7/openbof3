#include <engine/core/io/name_table.hpp>
#include <engine/core/platform/directory_mount.hpp>

#include "backend.hpp"

#include <string>
#include <utility>
#include <vector>

namespace platform {
namespace {
using io::VfsError;

std::expected<void, VfsError> ScanInto(const backend::directory_handle& directory, const std::string& prefix,
                                       core::usize depth, const DirectoryLimits& limits,
                                       std::vector<std::string>& files) {
    if (depth > limits.max_depth) return std::unexpected(VfsError::TooLarge);
    return backend::ForEachEntry(
        directory, [&](std::string_view name, const backend::EntryStatus& status) -> std::expected<void, VfsError> {
            if (status.regular) {
                if (files.size() == limits.max_files) return std::unexpected(VfsError::TooLarge);
                files.push_back(prefix + std::string(name));
            } else if (status.directory) {
                auto child = backend::OpenDirectory(directory, name);
                if (!child) return std::unexpected(child.error());
                return ScanInto(*child, prefix + std::string(name) + '/', depth + 1, limits, files);
            }
            return {};
        });
}

class DirectoryMount final : public io::Mount {
public:
    DirectoryMount(backend::directory_handle root, io::NameTable names, std::vector<std::string> files)
        : m_root(std::move(root)), m_names(std::move(names)), m_files(std::move(files)) {}

    std::expected<io::EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (m_names.IsDirectory(path)) return io::EntryInfo{0, true};
        return Open(path).transform(
            [](const std::unique_ptr<io::ByteSource>& file) { return io::EntryInfo{file->size()}; });
    }

    std::expected<std::unique_ptr<io::ByteSource>, VfsError> Open(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        return backend::OpenRelative(m_root, m_files[*index]);
    }

    std::expected<std::vector<io::DirEntry>, VfsError> List(std::string_view directory) const override {
        return m_names.List(directory);
    }

private:
    backend::directory_handle m_root;
    io::NameTable m_names;
    std::vector<std::string> m_files; // on-disk relative spelling, by name_table index
};

} // namespace

std::expected<std::shared_ptr<const io::Mount>, VfsError> MakeDirectoryMount(const std::filesystem::path& root,
                                                                             DirectoryLimits limits) {
    auto opened = backend::OpenRoot(root, backend::RootAccess::Read);
    if (!opened) return std::unexpected(opened.error());
    std::vector<std::string> files;
    auto walked = ScanInto(*opened, "", 0, limits, files);
    if (!walked) return std::unexpected(walked.error());
    const std::vector<std::string_view> raw(files.begin(), files.end());
    auto names = io::NameTable::Build(raw);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const DirectoryMount>(std::move(*opened), std::move(*names), std::move(files));
}

} // namespace platform
