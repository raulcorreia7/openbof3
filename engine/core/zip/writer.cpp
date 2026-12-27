#include <engine/core/zip/writer.hpp>

#include <cstring>
#include <limits>
#include <mz.h>
#include <mz_strm.h>
#include <mz_strm_mem.h>
#include <mz_zip.h>
#include <utility>

namespace io {

namespace {

constexpr core::u16 kZipVersionMadeByUnix = (3u << 8u) | 45u;
constexpr core::u32 kUnixRegularFile0644 = (0100644u << 16u);
// Fixed deterministic timestamp: 1980-01-01 00:00:00 UTC (315532800).
constexpr time_t kDeterministicEpoch1980 = 315532800;

struct MzZipWriteGuard {
    void* zip = nullptr;
    void* mem = nullptr;
    bool open = false;

    ~MzZipWriteGuard() {
        if (zip != nullptr) {
            if (open) mz_zip_close(zip);
            mz_zip_delete(&zip);
        }
        if (mem != nullptr) {
            mz_stream_mem_delete(&mem);
        }
    }
};

[[nodiscard]] core::u16 ToMzMethod(ZipCompression c) noexcept {
    switch (c) {
    case ZipCompression::Stored:
        return MZ_COMPRESS_METHOD_STORE;
    case ZipCompression::Deflate:
        return MZ_COMPRESS_METHOD_DEFLATE;
    case ZipCompression::Zstd:
#if defined(HAVE_ZSTD)
        return MZ_COMPRESS_METHOD_ZSTD;
#else
        return MZ_COMPRESS_METHOD_DEFLATE;
#endif
    }
    return MZ_COMPRESS_METHOD_DEFLATE;
}

} // namespace

std::expected<std::vector<std::byte>, VfsError> WriteZipBytes(std::span<const ZipWriteEntry> entries) {
    MzZipWriteGuard guard{};
    guard.mem = mz_stream_mem_create();
    if (guard.mem == nullptr) return std::unexpected(VfsError::Io);
    constexpr core::i32 kMemStreamGrowBytes = 65536;
    mz_stream_mem_set_grow_size(guard.mem, kMemStreamGrowBytes);
    if (mz_stream_open(guard.mem, nullptr, MZ_OPEN_MODE_CREATE) != MZ_OK) {
        return std::unexpected(VfsError::Io);
    }

    guard.zip = mz_zip_create();
    if (guard.zip == nullptr) return std::unexpected(VfsError::Io);
    if (mz_zip_open(guard.zip, guard.mem, MZ_OPEN_MODE_WRITE) != MZ_OK) {
        return std::unexpected(VfsError::Io);
    }
    guard.open = true;

    for (const ZipWriteEntry& entry : entries) {
        if (entry.path.empty() || entry.path.size() > std::numeric_limits<core::u16>::max()) {
            return std::unexpected(VfsError::InvalidPath);
        }
        if (entry.data.size() > static_cast<core::usize>(std::numeric_limits<core::i32>::max())) {
            return std::unexpected(VfsError::TooLarge);
        }
        mz_zip_file info{};
        info.version_madeby = kZipVersionMadeByUnix;
        info.flag = MZ_ZIP_FLAG_UTF8;
        info.compression_method = entry.data.empty() ? MZ_COMPRESS_METHOD_STORE : ToMzMethod(entry.compression);
        info.modified_date = kDeterministicEpoch1980;
        info.external_fa = kUnixRegularFile0644;
        info.filename = entry.path.data();
        info.filename_size = static_cast<core::u16>(entry.path.size());
        info.uncompressed_size = static_cast<core::i64>(entry.data.size());

        const core::i16 level =
            info.compression_method == MZ_COMPRESS_METHOD_STORE ? core::i16{0} : MZ_COMPRESS_LEVEL_DEFAULT;
        if (mz_zip_entry_write_open(guard.zip, &info, level, 0, nullptr) != MZ_OK) {
            return std::unexpected(VfsError::Io);
        }
        if (!entry.data.empty()) {
            const core::i32 written =
                mz_zip_entry_write(guard.zip, entry.data.data(), static_cast<core::i32>(entry.data.size()));
            if (std::cmp_not_equal(written, entry.data.size())) {
                (void)mz_zip_entry_close(guard.zip);
                return std::unexpected(VfsError::Io);
            }
        }
        if (mz_zip_entry_close(guard.zip) != MZ_OK) {
            return std::unexpected(VfsError::Io);
        }
    }

    guard.open = false;
    if (mz_zip_close(guard.zip) != MZ_OK) return std::unexpected(VfsError::Io);

    const void* buf = nullptr;
    core::i32 len = 0;
    if (mz_stream_mem_get_buffer(guard.mem, &buf) != MZ_OK || buf == nullptr) {
        return std::unexpected(VfsError::Io);
    }
    mz_stream_mem_get_buffer_length(guard.mem, &len);
    if (len < 0) return std::unexpected(VfsError::Io);
    std::vector<std::byte> out(static_cast<core::usize>(len));
    if (len > 0) std::memcpy(out.data(), buf, static_cast<core::usize>(len));
    return out;
}

} // namespace io
