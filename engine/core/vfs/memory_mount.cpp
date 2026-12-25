#include <engine/core/checked.hpp>
#include <engine/core/vfs/name_table.hpp>

#include <utility>

namespace io {
namespace {

class MemoryMount final : public Mount {
public:
    MemoryMount(NameTable names, std::vector<NamedBytes> files)
        : m_names(std::move(names)), m_files(std::move(files)) {}

    std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (index) return EntryInfo{m_files[*index].bytes.size()};
        if (m_names.IsDirectory(path)) return EntryInfo{0, true};
        return std::unexpected(VfsError::NotFound);
    }

    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        return std::make_unique<MemorySource>(std::span<const std::byte>(m_files[*index].bytes));
    }

    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        return m_names.List(directory);
    }

private:
    NameTable m_names;
    std::vector<NamedBytes> m_files;
};

class SliceMount final : public Mount {
public:
    SliceMount(const ByteSource& backing, NameTable names, std::vector<NamedRange> files)
        : m_backing(backing), m_names(std::move(names)), m_files(std::move(files)) {}

    std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (index) return EntryInfo{m_files[*index].size};
        if (m_names.IsDirectory(path)) return EntryInfo{0, true};
        return std::unexpected(VfsError::NotFound);
    }

    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        const auto& file = m_files[*index];
        return std::make_unique<SliceSource>(m_backing, file.offset, file.size);
    }

    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        return m_names.List(directory);
    }

private:
    const ByteSource& m_backing;
    NameTable m_names;
    std::vector<NamedRange> m_files;
};

template <class File> std::expected<NameTable, VfsError> NamesOf(const std::vector<File>& files) {
    std::vector<std::string_view> raw;
    raw.reserve(files.size());
    for (const auto& file : files) raw.push_back(file.path);
    return NameTable::Build(raw);
}

} // namespace

std::expected<std::shared_ptr<const Mount>, VfsError> MakeMemoryMount(std::vector<NamedBytes> files) {
    auto names = NamesOf(files);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const MemoryMount>(std::move(*names), std::move(files));
}

std::expected<std::shared_ptr<const Mount>, VfsError> MakeSliceMount(const ByteSource& backing,
                                                                     std::vector<NamedRange> files) {
    auto names = NamesOf(files);
    if (!names) return std::unexpected(names.error());
    for (const auto& file : files) {
        const auto end = core::CheckedAdd(file.offset, file.size);
        if (!end || *end > backing.size()) return std::unexpected(VfsError::Corrupt);
    }
    return std::make_shared<const SliceMount>(backing, std::move(*names), std::move(files));
}

} // namespace io
