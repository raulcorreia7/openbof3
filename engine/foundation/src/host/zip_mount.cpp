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

#if defined(__GNUC__) || defined(__clang__)
extern "C" __attribute__((weak)) std::mutex* engine_core_physfs_global_mutex() noexcept;
#endif

[[nodiscard]] std::mutex& physfs_mutex() noexcept {
#if defined(__GNUC__) || defined(__clang__)
    if (engine_core_physfs_global_mutex != nullptr) {
        return *engine_core_physfs_global_mutex();
    }
#endif
    static std::mutex fallback;
    return fallback;
}

std::atomic<std::uint64_t> g_mount_counter{1};

bool ensure_physfs_init() {
    std::scoped_lock lock(physfs_mutex());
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
        : archive_path_(std::move(archive_path)), mount_point_(std::move(mount_point)), names_(std::move(names)),
          entries_(std::move(entries)) {}

    ~zip_mount() override {
        std::scoped_lock lock(physfs_mutex());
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
        std::vector<std::byte> bytes(static_cast<std::size_t>(found.size));
        {
            const std::scoped_lock lock(physfs_mutex());
            PHYSFS_File* file = PHYSFS_openRead(vpath.c_str());
            if (file == nullptr) return std::unexpected(vfs_error::corrupt);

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
        }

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

constexpr std::uint64_t kMaxCentralDirectoryBytes = std::uint64_t{64} * 1024u * 1024u;

std::expected<void, vfs_error> read_and_parse_central_directory(const std::filesystem::path& archive,
                                                                const zip_limits& limits,
                                                                std::vector<std::string>& names,
                                                                std::vector<entry>& entries) {
    errno = 0;
    std::ifstream in(archive, std::ios::binary | std::ios::ate);
    if (!in) {
        const int err = errno;
        if (err == ENOENT) return std::unexpected(vfs_error::not_found);
        if (err == EACCES || err == EPERM) return std::unexpected(vfs_error::denied);
        return std::unexpected(vfs_error::io);
    }
    const auto raw_sz = in.tellg();
    if (raw_sz < 0) return std::unexpected(vfs_error::io);
    const auto file_size = static_cast<std::uint64_t>(raw_sz);
    if (file_size < 22u) return std::unexpected(vfs_error::corrupt);

    // Seek-only EOCD read: read at most the trailing 65,557 bytes (22-byte EOCD + 65,535-byte max comment).
    const std::uint64_t tail_offset = file_size > 65557u ? (file_size - 65557u) : 0u;
    const auto tail_size = static_cast<std::size_t>(file_size - tail_offset);
    std::vector<std::uint8_t> tail(tail_size);
    in.seekg(static_cast<std::streamoff>(tail_offset), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail.size()))) {
        return std::unexpected(vfs_error::io);
    }

    std::size_t eocd_rel = std::string::npos;
    for (std::size_t i = tail.size() - 22u;; --i) {
        if (rd32(tail.data() + i) == 0x06054B50u) {
            const std::uint16_t comment_len = rd16(tail.data() + i + 20u);
            if (i + 22u + comment_len == tail.size()) {
                eocd_rel = i;
                break;
            }
        }
        if (i == 0u) break;
    }
    if (eocd_rel == std::string::npos) return std::unexpected(vfs_error::corrupt);

    const std::uint64_t eocd_offset = tail_offset + static_cast<std::uint64_t>(eocd_rel);
    const std::uint16_t total_entries = rd16(tail.data() + eocd_rel + 10u);
    const std::uint32_t cd_size = rd32(tail.data() + eocd_rel + 12u);
    const std::uint32_t cd_offset = rd32(tail.data() + eocd_rel + 16u);
    if (static_cast<std::uint64_t>(cd_offset) + static_cast<std::uint64_t>(cd_size) > eocd_offset) {
        return std::unexpected(vfs_error::corrupt);
    }
    if (total_entries > limits.max_entries || static_cast<std::uint64_t>(cd_size) > kMaxCentralDirectoryBytes) {
        return std::unexpected(vfs_error::too_large);
    }

    // Seek-only Central Directory slice read: never loads compressed entry payloads into RAM.
    std::vector<std::uint8_t> cd(static_cast<std::size_t>(cd_size));
    if (!cd.empty()) {
        in.seekg(static_cast<std::streamoff>(cd_offset), std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cd.size()))) {
            return std::unexpected(vfs_error::io);
        }
    }

    std::size_t pos = 0;
    const std::size_t cd_end = cd.size();
    std::uint64_t total_uncompressed = 0;

    for (std::uint16_t i = 0; i < total_entries; ++i) {
        if (pos + 46u > cd_end || rd32(cd.data() + pos) != 0x02014B50u) {
            return std::unexpected(vfs_error::corrupt);
        }
        const std::uint16_t flags = rd16(cd.data() + pos + 8u);
        const std::uint16_t method = rd16(cd.data() + pos + 10u);
        const std::uint32_t crc = rd32(cd.data() + pos + 16u);
        const std::uint32_t comp_size = rd32(cd.data() + pos + 20u);
        const std::uint32_t uncomp_size = rd32(cd.data() + pos + 24u);
        const std::uint16_t name_len = rd16(cd.data() + pos + 28u);
        const std::uint16_t extra_len = rd16(cd.data() + pos + 30u);
        const std::uint16_t comment_len = rd16(cd.data() + pos + 32u);
        const std::uint32_t local_off = rd32(cd.data() + pos + 42u);

        const std::size_t next_pos = pos + 46u + name_len + extra_len + comment_len;
        if (next_pos > cd_end) return std::unexpected(vfs_error::corrupt);
        if (static_cast<std::uint64_t>(local_off) + 30u > cd_offset) {
            return std::unexpected(vfs_error::corrupt);
        }

        const std::string_view name(reinterpret_cast<const char*>(cd.data() + pos + 46u), name_len);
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
    std::vector<std::string> names;
    std::vector<entry> entries;
    if (auto parsed = read_and_parse_central_directory(archive, limits, names, entries); !parsed) {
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
        std::scoped_lock lock(physfs_mutex());
        if (PHYSFS_mount(archive_str.c_str(), mount_point.c_str(), 1) == 0) {
            return std::unexpected(vfs_error::corrupt);
        }
    }

    return std::make_shared<const zip_mount>(std::move(archive_str), std::move(mount_point), std::move(*table),
                                             std::move(entries));
}

} // namespace foundation::host
