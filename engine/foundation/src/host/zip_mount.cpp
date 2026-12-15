#include <foundation/base/checked.hpp>
#include <foundation/host/zip_mount.hpp>
#include <foundation/io/name_table.hpp>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <mutex>
#include <physfs.h>
#include <string>
#include <utility>
#include <vector>
#include <zlib.h>

namespace foundation::host {
namespace {
using io::vfs_error;

std::mutex g_physfs_zip_mutex;
std::atomic<std::uint64_t> g_mount_counter{1};

bool ensure_physfs_init() {
    std::scoped_lock lock(g_physfs_zip_mutex);
    if (PHYSFS_isInit() == 0) {
        if (PHYSFS_init(nullptr) == 0) return false;
        PHYSFS_permitSymbolicLinks(0);
    }
    return true;
}

struct entry {
    std::string raw_name;
    std::uint64_t size = 0;
    std::uint32_t crc32 = 0;
};

[[nodiscard]] std::uint16_t rd16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8u));
}

[[nodiscard]] std::uint32_t rd32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) | (static_cast<std::uint32_t>(p[3]) << 24u);
}

class zip_mount final : public io::mount {
public:
    zip_mount(std::string archive_path, std::string mount_point, io::name_table names, std::vector<entry> entries)
        : archive_path_(std::move(archive_path)),
          mount_point_(std::move(mount_point)),
          names_(std::move(names)),
          entries_(std::move(entries)) {}

    ~zip_mount() override {
        std::scoped_lock lock(g_physfs_zip_mutex);
        (void)PHYSFS_unmount(archive_path_.c_str());
    }

    std::expected<io::entry_info, vfs_error> stat(std::string_view path) const override {
        if (const auto index = names_.find(path)) return io::entry_info{entries_[*index].size, false};
        if (names_.is_directory(path)) return io::entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<io::byte_source>, vfs_error> open(std::string_view path) const override {
        const auto index = names_.find(path);
        if (!index) return std::unexpected(vfs_error::not_found);
        const auto& found = entries_[*index];

        const std::string vpath = mount_point_ + "/" + found.raw_name;
        const std::scoped_lock lock(g_physfs_zip_mutex);
        PHYSFS_File* file = PHYSFS_openRead(vpath.c_str());
        if (file == nullptr) return std::unexpected(vfs_error::corrupt);

        std::vector<std::byte> bytes(static_cast<std::size_t>(found.size));
        if (found.size > 0) {
            const PHYSFS_sint64 got = PHYSFS_readBytes(file, bytes.data(), static_cast<PHYSFS_uint64>(found.size));
            if (got != static_cast<PHYSFS_sint64>(found.size)) {
                PHYSFS_close(file);
                return std::unexpected(vfs_error::corrupt);
            }
        }
        std::byte extra{};
        const PHYSFS_sint64 extra_got = PHYSFS_readBytes(file, &extra, 1);
        PHYSFS_close(file);
        if (extra_got != 0) return std::unexpected(vfs_error::corrupt);

        const std::uint32_t actual_crc = static_cast<std::uint32_t>(
            ::crc32(0u, reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uInt>(bytes.size())));
        if (actual_crc != found.crc32) return std::unexpected(vfs_error::corrupt);

        return std::make_unique<io::memory_source>(std::move(bytes));
    }

    std::expected<std::vector<io::dir_entry>, vfs_error> list(std::string_view directory) const override {
        return names_.list(directory);
    }

private:
    std::string archive_path_;
    std::string mount_point_;
    io::name_table names_;
    std::vector<entry> entries_;
};

std::expected<std::vector<std::uint8_t>, vfs_error> read_archive_bytes(const std::filesystem::path& archive) {
    errno = 0;
    std::ifstream in(archive, std::ios::binary | std::ios::ate);
    if (!in) {
        const int err = errno;
        if (err == ENOENT) return std::unexpected(vfs_error::not_found);
        if (err == EACCES || err == EPERM) return std::unexpected(vfs_error::denied);
        return std::unexpected(vfs_error::io);
    }
    const auto sz = in.tellg();
    if (sz < 0) return std::unexpected(vfs_error::io);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!buf.empty() && !in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
        return std::unexpected(vfs_error::io);
    }
    return buf;
}

std::expected<void, vfs_error> parse_central_directory(const std::vector<std::uint8_t>& buf, const zip_limits& limits,
                                                       std::vector<std::string>& names, std::vector<entry>& entries) {
    if (buf.size() < 22u) return std::unexpected(vfs_error::corrupt);

    const std::size_t min_eocd = buf.size() > 65557u ? buf.size() - 65557u : 0u;
    std::size_t eocd = std::string::npos;
    for (std::size_t i = buf.size() - 22u;; --i) {
        if (rd32(buf.data() + i) == 0x06054B50u) {
            const std::uint16_t comment_len = rd16(buf.data() + i + 20u);
            if (i + 22u + comment_len == buf.size()) {
                eocd = i;
                break;
            }
        }
        if (i == min_eocd) break;
    }
    if (eocd == std::string::npos) return std::unexpected(vfs_error::corrupt);

    const std::uint16_t total_entries = rd16(buf.data() + eocd + 10u);
    const std::uint32_t cd_size = rd32(buf.data() + eocd + 12u);
    const std::uint32_t cd_offset = rd32(buf.data() + eocd + 16u);
    if (static_cast<std::uint64_t>(cd_offset) + static_cast<std::uint64_t>(cd_size) > eocd) {
        return std::unexpected(vfs_error::corrupt);
    }
    if (total_entries > limits.max_entries) return std::unexpected(vfs_error::too_large);

    std::size_t pos = cd_offset;
    const std::size_t cd_end = static_cast<std::size_t>(cd_offset) + static_cast<std::size_t>(cd_size);
    std::uint64_t total_uncompressed = 0;

    for (std::uint16_t i = 0; i < total_entries; ++i) {
        if (pos + 46u > cd_end || rd32(buf.data() + pos) != 0x02014B50u) {
            return std::unexpected(vfs_error::corrupt);
        }
        const std::uint16_t flags = rd16(buf.data() + pos + 8u);
        const std::uint16_t method = rd16(buf.data() + pos + 10u);
        const std::uint32_t crc = rd32(buf.data() + pos + 16u);
        const std::uint32_t comp_size = rd32(buf.data() + pos + 20u);
        const std::uint32_t uncomp_size = rd32(buf.data() + pos + 24u);
        const std::uint16_t name_len = rd16(buf.data() + pos + 28u);
        const std::uint16_t extra_len = rd16(buf.data() + pos + 30u);
        const std::uint16_t comment_len = rd16(buf.data() + pos + 32u);
        const std::uint32_t local_off = rd32(buf.data() + pos + 42u);

        const std::size_t next_pos = pos + 46u + name_len + extra_len + comment_len;
        if (next_pos > cd_end) return std::unexpected(vfs_error::corrupt);
        if (static_cast<std::uint64_t>(local_off) + 30u > cd_offset || rd32(buf.data() + local_off) != 0x04034B50u) {
            return std::unexpected(vfs_error::corrupt);
        }

        const std::string_view name(reinterpret_cast<const char*>(buf.data() + pos + 46u), name_len);
        pos = next_pos;
        if (name.ends_with('/')) continue;

        if ((flags & 1u) != 0u) return std::unexpected(vfs_error::denied);
        if (method != 0u && method != 8u) return std::unexpected(vfs_error::corrupt);

        const bool too_dense =
            uncomp_size > 0 && (comp_size == 0 || (uncomp_size - 1u) / comp_size >= limits.max_ratio);
        const auto next_total = base::checked_add<std::uint64_t>(total_uncompressed, uncomp_size);
        if (uncomp_size > limits.max_file_size || too_dense || !next_total || *next_total > limits.max_total_size) {
            return std::unexpected(vfs_error::too_large);
        }
        total_uncompressed = *next_total;

        names.emplace_back(name);
        entries.push_back(entry{std::string(name), uncomp_size, crc});
    }
    return {};
}

} // namespace

std::expected<std::shared_ptr<const io::mount>, vfs_error> make_zip_mount(const std::filesystem::path& archive,
                                                                          zip_limits limits) {
    auto bytes = read_archive_bytes(archive);
    if (!bytes) return std::unexpected(bytes.error());

    std::vector<std::string> names;
    std::vector<entry> entries;
    if (auto parsed = parse_central_directory(*bytes, limits, names, entries); !parsed) {
        return std::unexpected(parsed.error());
    }

    const std::vector<std::string_view> raw(names.begin(), names.end());
    auto table = io::name_table::build(raw);
    if (!table) return std::unexpected(table.error());

    if (!ensure_physfs_init()) return std::unexpected(vfs_error::io);
    const auto u8path = archive.u8string();
    std::string archive_str(reinterpret_cast<const char*>(u8path.data()), u8path.size());
    std::string mount_point = "__zip_mount_" + std::to_string(g_mount_counter.fetch_add(1, std::memory_order_relaxed));

    {
        std::scoped_lock lock(g_physfs_zip_mutex);
        if (PHYSFS_mount(archive_str.c_str(), mount_point.c_str(), 1) == 0) {
            return std::unexpected(vfs_error::corrupt);
        }
    }

    return std::make_shared<const zip_mount>(std::move(archive_str), std::move(mount_point), std::move(*table),
                                             std::move(entries));
}

} // namespace foundation::host
