#include <foundation/base/checked.hpp>
#include <foundation/host/zip_mount.hpp>
#include <foundation/io/name_table.hpp>

#include <cerrno>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <zip.h>

namespace foundation::host {
namespace {
using io::vfs_error;

struct entry {
    zip_uint64_t index;
    std::uint64_t size;
};

class zip_mount final : public io::mount {
public:
    zip_mount(zip_t* archive, io::name_table names, std::vector<entry> entries)
        : archive_(archive), names_(std::move(names)), entries_(std::move(entries)) {}
    ~zip_mount() override { zip_discard(archive_); }

    std::expected<io::entry_info, vfs_error> stat(std::string_view path) const override {
        if (const auto index = names_.find(path)) return io::entry_info{entries_[*index].size, false};
        if (names_.is_directory(path)) return io::entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<io::byte_source>, vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(vfs_error::not_found);
        const auto& found = entries_[*index];

        const std::scoped_lock lock(mutex_); // a libzip archive handle is not thread safe
        const std::unique_ptr<zip_file_t, int (*)(zip_file_t*)> file(zip_fopen_index(archive_, found.index, 0), zip_fclose);
        if (!file) return std::unexpected(vfs_error::corrupt);
        std::vector<std::byte> bytes(static_cast<std::size_t>(found.size));
        // Reading one byte past the promised size proves the length; libzip checks the CRC at the end.
        std::byte extra{};
        if (zip_fread(file.get(), bytes.data(), bytes.size()) != static_cast<zip_int64_t>(bytes.size()) ||
            zip_fread(file.get(), &extra, 1) != 0)
            return std::unexpected(vfs_error::corrupt);
        return std::make_unique<io::memory_source>(std::move(bytes));
    }

    std::expected<std::vector<io::dir_entry>, vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    zip_t* archive_;
    io::name_table names_;
    std::vector<entry> entries_;
    mutable std::mutex mutex_;
};

// libzip's file source takes UTF-8 on Windows and opens close-on-exec on POSIX.
std::expected<zip_t*, vfs_error> open_archive(const std::filesystem::path& archive) {
    const auto name = archive.u8string();
    zip_error_t error;
    zip_error_init(&error);
    const std::unique_ptr<zip_error_t, void (*)(zip_error_t*)> cleanup(&error, zip_error_fini);
    zip_source_t* source = zip_source_file_create(reinterpret_cast<const char*>(name.c_str()), 0, -1, &error);
    zip_t* opened = source ? zip_open_from_source(source, ZIP_RDONLY | ZIP_CHECKCONS, &error) : nullptr;
    if (opened) return opened;
    if (source) zip_source_free(source);
    switch (zip_error_code_zip(&error)) {
    case ZIP_ER_NOENT: return std::unexpected(vfs_error::not_found);
    case ZIP_ER_OPEN: {
        const int system = zip_error_code_system(&error);
        return std::unexpected(system == EACCES || system == EPERM ? vfs_error::denied : vfs_error::io);
    }
    case ZIP_ER_READ: case ZIP_ER_SEEK: case ZIP_ER_MEMORY: return std::unexpected(vfs_error::io);
    default: return std::unexpected(vfs_error::corrupt);
    }
}

// Reads the central directory into names and sizes, enforcing the limits before anything is exposed.
std::expected<void, vfs_error> index_entries(zip_t* archive, const zip_limits& limits, std::vector<std::string>& names,
                                             std::vector<entry>& entries) {
    const auto count = zip_get_num_entries(archive, 0);
    if (count < 0) return std::unexpected(vfs_error::corrupt);
    if (static_cast<std::uint64_t>(count) > limits.max_entries) return std::unexpected(vfs_error::too_large);

    std::uint64_t total = 0;
    for (zip_uint64_t i = 0; i < static_cast<zip_uint64_t>(count); ++i) {
        zip_stat_t status;
        zip_stat_init(&status);
        constexpr auto required = ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_COMP_SIZE | ZIP_STAT_COMP_METHOD |
                                  ZIP_STAT_ENCRYPTION_METHOD;
        if (zip_stat_index(archive, i, 0, &status) != 0 || (status.valid & required) != required)
            return std::unexpected(vfs_error::corrupt);
        const std::string_view name = status.name;
        if (name.ends_with('/')) continue; // directories are implied by file names

        if (status.encryption_method != ZIP_EM_NONE) return std::unexpected(vfs_error::denied);
        if (!zip_compression_method_supported(status.comp_method, 0)) return std::unexpected(vfs_error::corrupt);
        // A tiny compressed size that inflates hugely is a zip bomb, whatever the absolute size.
        // size / comp_size > max_ratio, exactly and without overflow: (size - 1) / comp_size >= max_ratio.
        const bool too_dense =
            status.size > 0 && (status.comp_size == 0 || (status.size - 1) / status.comp_size >= limits.max_ratio);
        const auto next_total = base::checked_add<std::uint64_t>(total, status.size);
        if (status.size > limits.max_file_size || too_dense || !next_total || *next_total > limits.max_total_size)
            return std::unexpected(vfs_error::too_large);
        total = *next_total;

        names.emplace_back(name);
        entries.push_back({i, status.size});
    }
    return {};
}

}

std::expected<std::shared_ptr<const io::mount>, vfs_error> make_zip_mount(const std::filesystem::path& archive, zip_limits limits) {
    auto opened_archive = open_archive(archive);
    if (!opened_archive) return std::unexpected(opened_archive.error());
    zip_t* opened = *opened_archive;
    std::unique_ptr<zip_t, void (*)(zip_t*)> guard(opened, zip_discard);

    std::vector<std::string> names;
    std::vector<entry> entries;
    if (auto indexed = index_entries(opened, limits, names, entries); !indexed) return std::unexpected(indexed.error());
    const std::vector<std::string_view> raw(names.begin(), names.end());
    auto table = io::name_table::build(raw);
    if (!table) return std::unexpected(table.error());
    auto mount = std::make_shared<const zip_mount>(opened, std::move(*table), std::move(entries));
    (void)guard.release(); // the mount owns the archive now
    return mount;
}

}
