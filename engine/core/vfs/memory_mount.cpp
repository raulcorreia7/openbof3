#include <engine/core/checked.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/source.hpp>

#include <utility>

namespace io {
namespace {

class MemoryMount final : public Mount {
public:
    MemoryMount(NameTable names, std::vector<NamedBytes> files)
        : m_names(std::move(names)), m_files(std::move(files)) {}

    core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override {
        return m_names.Stat(path, [this](core::usize index) { return m_files[index].bytes.size(); });
    }

    core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        return std::make_unique<MemorySource>(core::ByteSpan(m_files[*index].bytes));
    }

    core::Expected<void, VfsError> WithFile(core::StrView path, FileVisitor visit) const override {
        return m_names.FileIndex(path).and_then(
            [this, visit](core::usize index) { return visit(MemorySource{core::ByteSpan{m_files[index].bytes}}); });
    }

    core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override {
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

    core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override {
        return m_names.Stat(path, [this](core::usize index) { return m_files[index].size; });
    }

    core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        const auto& file = m_files[*index];
        return std::make_unique<SliceSource>(m_backing, file.offset, file.size);
    }

    core::Expected<void, VfsError> WithFile(core::StrView path, FileVisitor visit) const override {
        return m_names.FileIndex(path).and_then([this, visit](core::usize index) {
            const auto& file = m_files[index];
            return visit(SliceSource{m_backing, file.offset, file.size});
        });
    }

    core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override {
        return m_names.List(directory);
    }

private:
    const ByteSource& m_backing;
    NameTable m_names;
    std::vector<NamedRange> m_files;
};

template <class File> core::Expected<NameTable, VfsError> NamesOf(const std::vector<File>& files) {
    std::vector<core::StrView> raw;
    raw.reserve(files.size());
    for (const auto& file : files) raw.push_back(file.path);
    return NameTable::Build(raw);
}

} // namespace

core::Expected<std::shared_ptr<const Mount>, VfsError> MakeMemoryMount(std::vector<NamedBytes> files) {
    auto names = NamesOf(files);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const MemoryMount>(std::move(*names), std::move(files));
}

core::Expected<std::shared_ptr<const Mount>, VfsError> MakeSliceMount(const ByteSource& backing,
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
