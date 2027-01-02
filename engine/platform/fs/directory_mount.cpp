#include <engine/core/vfs/name_table.hpp>
#include <engine/platform/fs/directory_mount.hpp>

#include "backend.hpp"

#include <string>
#include <utility>
#include <vector>

namespace platform {
namespace {
using io::VfsError;

core::Expected<void, VfsError> ScanInto(const backend::directory_handle& directory, const core::Str& prefix,
                                        core::usize depth, const DirectoryLimits& limits,
                                        std::vector<core::Str>& files) {
    if (depth > limits.max_depth) return std::unexpected(VfsError::TooLarge);
    return backend::ForEachEntry(
        directory, [&](core::StrView name, const backend::EntryStatus& status) -> core::Expected<void, VfsError> {
            if (status.regular) {
                if (files.size() == limits.max_files) return std::unexpected(VfsError::TooLarge);
                files.push_back(prefix + core::Str(name));
            } else if (status.directory) {
                auto child = backend::OpenDirectory(directory, name);
                if (!child) return std::unexpected(child.error());
                return ScanInto(*child, prefix + core::Str(name) + '/', depth + 1, limits, files);
            }
            return {};
        });
}

class DirectoryMount final : public io::Mount {
public:
    DirectoryMount(backend::directory_handle root, io::NameTable names, std::vector<core::Str> files)
        : m_root(std::move(root)), m_names(std::move(names)), m_files(std::move(files)) {}

    core::Expected<io::EntryInfo, VfsError> Stat(core::StrView path) const override {
        if (m_names.IsDirectory(path)) return io::EntryInfo{0, true};
        io::EntryInfo info{};
        const auto read = WithFile(path, [&](const io::ByteSource& file) -> core::Expected<void, VfsError> {
            info.size = file.size();
            return {};
        });
        if (!read) return std::unexpected(read.error());
        return info;
    }

    core::Expected<std::unique_ptr<io::ByteSource>, VfsError> Open(core::StrView path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        return backend::OpenRelative(m_root, m_files[*index]);
    }

    core::Expected<void, VfsError> WithFile(core::StrView path, FileVisitor visit) const override {
        return m_names.FileIndex(path).and_then(
            [this, visit](core::usize index) { return backend::WithRelativeFile(m_root, m_files[index], visit); });
    }

    core::Expected<std::vector<io::DirEntry>, VfsError> List(core::StrView directory) const override {
        return m_names.List(directory);
    }

private:
    backend::directory_handle m_root;
    io::NameTable m_names;
    std::vector<core::Str> m_files; // on-disk relative spelling, by name_table index
};

} // namespace

core::Expected<std::shared_ptr<const io::Mount>, VfsError> MakeDirectoryMount(const std::filesystem::path& root,
                                                                              DirectoryLimits limits) {
    auto opened = backend::OpenRoot(root, backend::RootAccess::Read);
    if (!opened) return std::unexpected(opened.error());
    std::vector<core::Str> files;
    auto walked = ScanInto(*opened, "", 0, limits, files);
    if (!walked) return std::unexpected(walked.error());
    const std::vector<core::StrView> raw(files.begin(), files.end());
    auto names = io::NameTable::Build(raw);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const DirectoryMount>(std::move(*opened), std::move(*names), std::move(files));
}

} // namespace platform
