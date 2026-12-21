#include <foundation/base/checked.hpp>
#include <foundation/io/name_table.hpp>

#include <utility>

namespace foundation::io {
namespace {

class memory_mount final : public mount {
public:
    memory_mount(name_table names, std::vector<named_bytes> files)
        : names_(std::move(names)), files_(std::move(files)) {}

    std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        const auto index = names_.find(path);
        if (index) return entry_info{files_[*index].bytes.size()};
        if (names_.is_directory(path)) return entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(vfs_error::not_found);
        return std::make_unique<memory_source>(std::span<const std::byte>(files_[*index].bytes));
    }

    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    name_table names_;
    std::vector<named_bytes> files_;
};

class slice_mount final : public mount {
public:
    slice_mount(const byte_source& backing, name_table names, std::vector<named_range> files)
        : backing_(backing), names_(std::move(names)), files_(std::move(files)) {}

    std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        const auto index = names_.find(path);
        if (index) return entry_info{files_[*index].size};
        if (names_.is_directory(path)) return entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(vfs_error::not_found);
        const auto& file = files_[*index];
        return std::make_unique<slice_source>(backing_, file.offset, file.size);
    }

    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    const byte_source& backing_;
    name_table names_;
    std::vector<named_range> files_;
};

template <class File> std::expected<name_table, vfs_error> names_of(const std::vector<File>& files) {
    std::vector<std::string_view> raw;
    raw.reserve(files.size());
    for (const auto& file : files) raw.push_back(file.path);
    return name_table::build(raw);
}

} // namespace

std::expected<std::shared_ptr<const mount>, vfs_error> make_memory_mount(std::vector<named_bytes> files) {
    auto names = names_of(files);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const memory_mount>(std::move(*names), std::move(files));
}

std::expected<std::shared_ptr<const mount>, vfs_error> make_slice_mount(const byte_source& backing,
                                                                        std::vector<named_range> files) {
    auto names = names_of(files);
    if (!names) return std::unexpected(names.error());
    for (const auto& file : files) {
        const auto end = base::checked_add(file.offset, file.size);
        if (!end || *end > backing.size()) return std::unexpected(vfs_error::corrupt);
    }
    return std::make_shared<const slice_mount>(backing, std::move(*names), std::move(files));
}

} // namespace foundation::io
