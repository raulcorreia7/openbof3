#include <bof3/legacy/disc_mount.hpp>
#include <foundation/io/name_table.hpp>

#include <utility>

namespace bof3::legacy {
namespace {

class disc_mount final : public foundation::io::mount {
public:
    disc_mount(std::shared_ptr<const DiscCueReader> reader, foundation::io::name_table names,
               std::vector<DiscFileEntry> entries)
        : reader_(std::move(reader)), names_(std::move(names)), entries_(std::move(entries)) {}

    std::expected<foundation::io::entry_info, foundation::io::vfs_error> stat(std::string_view path) const override {
        const auto index = names_.find(path);
        if (index) return foundation::io::entry_info{entries_[*index].size};
        if (names_.is_directory(path)) return foundation::io::entry_info{0, true};
        return std::unexpected(foundation::io::vfs_error::not_found);
    }

    std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(foundation::io::vfs_error::not_found);

        auto bytes = reader_->read_file(entries_[*index].path);
        if (!bytes) return std::unexpected(foundation::io::vfs_error::io);
        return std::make_unique<foundation::io::memory_source>(std::move(*bytes));
    }

    std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    std::shared_ptr<const DiscCueReader> reader_;
    foundation::io::name_table names_;
    std::vector<DiscFileEntry> entries_;
};

} // namespace

std::expected<std::shared_ptr<const foundation::io::mount>, foundation::io::vfs_error>
make_disc_mount(std::shared_ptr<const DiscCueReader> reader) {
    if (!reader || !reader->is_open()) return std::unexpected(foundation::io::vfs_error::io);

    auto entries = reader->list_files();
    std::vector<std::string_view> raw_names;
    raw_names.reserve(entries.size());
    for (const auto& entry : entries) raw_names.push_back(entry.path);

    auto names = foundation::io::name_table::build(raw_names);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const disc_mount>(std::move(reader), std::move(*names), std::move(entries));
}

} // namespace bof3::legacy
