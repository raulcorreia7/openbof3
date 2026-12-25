#include <bof3/assets/import/disc_mount.hpp>
#include <engine/core/vfs/name_table.hpp>

#include <utility>

namespace bof3::assets::import {
namespace {

class DiscMount final : public io::Mount {
public:
    DiscMount(DiscSource reader, io::NameTable names, std::vector<DiscFileEntry> entries)
        : m_reader(std::move(reader)), m_names(std::move(names)), m_entries(std::move(entries)) {}

    std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (index) return io::EntryInfo{m_entries[*index].size};
        if (m_names.IsDirectory(path)) return io::EntryInfo{0, true};
        return std::unexpected(io::VfsError::NotFound);
    }

    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(io::VfsError::NotFound);

        auto source = m_reader.OpenFile(m_entries[*index].path);
        if (!source) return std::unexpected(io::VfsError::Io);
        return std::move(*source);
    }

    std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view directory) const override {
        return m_names.List(directory);
    }

private:
    DiscSource m_reader;
    io::NameTable m_names;
    std::vector<DiscFileEntry> m_entries;
};

} // namespace

std::expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeDiscMount(const std::shared_ptr<const DiscSource>& reader) {
    if (!reader || !reader->IsOpen()) return std::unexpected(io::VfsError::Io);

    auto entries = reader->ListFiles();
    std::vector<std::string_view> raw_names;
    raw_names.reserve(entries.size());
    for (const auto& entry : entries) raw_names.push_back(entry.path);

    auto names = io::NameTable::Build(raw_names);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const DiscMount>(*reader, std::move(*names), std::move(entries));
}

} // namespace bof3::assets::import
