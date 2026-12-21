#include <foundation/host/directory_mount.hpp>
#include <foundation/io/name_table.hpp>

#include "backend.hpp"

#include <string>
#include <utility>
#include <vector>

namespace foundation::host {
namespace {
using io::vfs_error;

std::expected<void, vfs_error> scan_into(const backend::directory_handle& directory, const std::string& prefix,
                                         types::usize depth, const directory_limits& limits,
                                         std::vector<std::string>& files) {
    if (depth > limits.max_depth) return std::unexpected(vfs_error::too_large);
    return backend::for_each_entry(
        directory, [&](std::string_view name, const backend::entry_status& status) -> std::expected<void, vfs_error> {
            if (status.regular) {
                if (files.size() == limits.max_files) return std::unexpected(vfs_error::too_large);
                files.push_back(prefix + std::string(name));
            } else if (status.directory) {
                auto child = backend::open_directory(directory, name);
                if (!child) return std::unexpected(child.error());
                return scan_into(*child, prefix + std::string(name) + '/', depth + 1, limits, files);
            }
            return {};
        });
}

class directory_mount final : public io::mount {
public:
    directory_mount(backend::directory_handle root, io::name_table names, std::vector<std::string> files)
        : root_(std::move(root)), names_(std::move(names)), files_(std::move(files)) {}

    std::expected<io::entry_info, vfs_error> stat(std::string_view path) const override {
        if (names_.is_directory(path)) return io::entry_info{0, true};
        return open(path).transform(
            [](const std::unique_ptr<io::byte_source>& file) { return io::entry_info{file->size()}; });
    }

    std::expected<std::unique_ptr<io::byte_source>, vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(vfs_error::not_found);
        return backend::open_relative(root_, files_[*index]);
    }

    std::expected<std::vector<io::dir_entry>, vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    backend::directory_handle root_;
    io::name_table names_;
    std::vector<std::string> files_; // on-disk relative spelling, by name_table index
};

} // namespace

std::expected<std::shared_ptr<const io::mount>, vfs_error> make_directory_mount(const std::filesystem::path& root,
                                                                                directory_limits limits) {
    auto opened = backend::open_root(root, backend::root_access::read);
    if (!opened) return std::unexpected(opened.error());
    std::vector<std::string> files;
    auto walked = scan_into(*opened, "", 0, limits, files);
    if (!walked) return std::unexpected(walked.error());
    const std::vector<std::string_view> raw(files.begin(), files.end());
    auto names = io::name_table::build(raw);
    if (!names) return std::unexpected(names.error());
    return std::make_shared<const directory_mount>(std::move(*opened), std::move(*names), std::move(files));
}

} // namespace foundation::host
