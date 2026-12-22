#include <bof3/importer/disc_mount.hpp>
#include <engine/base/io/name_table.hpp>

#include <utility>

namespace bof3::importer {
namespace {

class disc_mount final : public io::mount {
public:
    disc_mount(DiscSource reader, io::name_table names, std::vector<DiscFileEntry> entries)
        : reader_(std::move(reader)), names_(std::move(names)), entries_(std::move(entries)) {}

    std::expected<io::entry_info, io::vfs_error> stat(std::string_view path) const override {
        const auto index = names_.find(path);
        if (index) return io::entry_info{entries_[*index].size};
        if (names_.is_directory(path)) return io::entry_info{0, true};
        return std::unexpected(io::vfs_error::not_found);
    }

    std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(io::vfs_error::not_found);

        auto source = reader_.open_file(entries_[*index].path);
        if (!source) return std::unexpected(io::vfs_error::io);
        return std::move(*source);
    }

    std::expected<std::vector<io::dir_entry>, io::vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    DiscSource reader_;
    io::name_table names_;
    std::vector<DiscFileEntry> entries_;
};

} // namespace

std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_disc_mount(const std::shared_ptr<const DiscSource>& reader) {
    if (!reader || !reader->is_open()) return std::unexpected(io::vfs_error::io);

    auto entries = reader->list_files();
    std::vector<std::string_view> raw_names;
    raw_names.reserve(entries.size());
    for (const auto& entry : entries) raw_names.push_back(entry.path);

    auto names = io::name_table::build(raw_names);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const disc_mount>(*reader, std::move(*names), std::move(entries));
}

} // namespace bof3::importer
