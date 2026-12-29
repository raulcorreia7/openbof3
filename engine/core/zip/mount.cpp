#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/zip/mount.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <mutex>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <utility>

using namespace core;

namespace io {
namespace {

using io::VfsError;

constexpr u16 kUnixFileTypeMask = 0170000u;
constexpr u16 kUnixSymlinkType = 0120000u;
constexpr u8 kHostSystemUnix = 3u;
constexpr u8 kHostSystemMacos = 19u;
constexpr u64 kEocdMinBytes = 22u;
constexpr u64 kMaxZipCommentBytes = 65535u;
constexpr u64 kZip64LocatorBytes = 20u;
constexpr u64 kZip64EocdMinBytes = 56u;
constexpr u32 kEocdSig = 0x06054B50u;
constexpr u32 kZip64LocatorSig = 0x07064B50u;
constexpr u32 kZip64EocdSig = 0x06064B50u;
constexpr u16 kEocdSentinel16 = 0xFFFFu;
constexpr u32 kEocdSentinel32 = 0xFFFFFFFFu;
constexpr usize kStoreVerifyChunkBytes = usize{64} * 1024u;

// Random-access slice that pins its parent ByteSource alive independently of ZipMount.
class SharedSliceSource final : public io::ByteSource {
public:
    SharedSliceSource(std::shared_ptr<const io::ByteSource> parent, u64 offset, u64 size)
        : m_parent(std::move(parent)), m_slice(*m_parent, offset, size) {}

    [[nodiscard]] u64 size() const noexcept override { return m_slice.size(); }

    [[nodiscard]] core::Expected<usize, io::ReadError> ReadAt(u64 offset, core::MutByteSpan out) const override {
        return m_slice.ReadAt(offset, out);
    }

private:
    std::shared_ptr<const io::ByteSource> m_parent; // declared first so it outlives m_slice
    io::SliceSource m_slice;
};

[[nodiscard]] core::Expected<void, VfsError> ReadZip64EocdBounds(const io::ByteSource& source, ByteSpan tail,
                                                                 u64 tail_start, u64 eocd_pos, u64& total_entries,
                                                                 u64& cd_size) {
    if (eocd_pos < kZip64LocatorBytes) return {};
    const u64 loc_pos = eocd_pos - kZip64LocatorBytes;
    std::array<byte, kZip64LocatorBytes> loc{};
    if (loc_pos >= tail_start && loc_pos + kZip64LocatorBytes <= tail_start + tail.size()) {
        const auto rel = static_cast<usize>(loc_pos - tail_start);
        std::copy_n(tail.data() + rel, kZip64LocatorBytes, loc.data());
    } else if (!io::ReadExact(source, loc_pos, MutByteSpan{loc})) {
        return std::unexpected(VfsError::Io);
    }
    if (ReadLe<u32>(ByteSpan{loc}, 0u) != kZip64LocatorSig) return {};

    const u64 z64_off = ReadLe<u64>(ByteSpan{loc}, 8u).value_or(0u);
    const auto z64_end = CheckedAdd(z64_off, kZip64EocdMinBytes);
    if (!z64_end || *z64_end > eocd_pos) return std::unexpected(VfsError::Corrupt);

    std::array<byte, kZip64EocdMinBytes> z64{};
    if (!io::ReadExact(source, z64_off, MutByteSpan{z64})) return std::unexpected(VfsError::Io);
    if (ReadLe<u32>(ByteSpan{z64}, 0u) != kZip64EocdSig) return std::unexpected(VfsError::Corrupt);

    const u64 z64_entries = ReadLe<u64>(ByteSpan{z64}, 32u).value_or(0u);
    const u64 z64_cd_size = ReadLe<u64>(ByteSpan{z64}, 40u).value_or(0u);
    if (total_entries == kEocdSentinel16 || z64_entries > total_entries) total_entries = z64_entries;
    if (cd_size == kEocdSentinel32 || z64_cd_size > cd_size) cd_size = z64_cd_size;
    return {};
}

// Enforces ZipLimits::max_directory_bytes and max_entries BEFORE minizip-ng allocates cd_mem_stream.
[[nodiscard]] core::Expected<void, VfsError> PrecheckCentralDirectoryBounds(const io::ByteSource& source,
                                                                            const ZipLimits& limits) {
    const u64 file_size = source.size();
    if (file_size < kEocdMinBytes) return std::unexpected(VfsError::Corrupt);

    const u64 tail_len = std::min<u64>(file_size, kEocdMinBytes + kMaxZipCommentBytes);
    const u64 tail_start = file_size - tail_len;
    std::vector<byte> tail(static_cast<usize>(tail_len));
    if (!io::ReadExact(source, tail_start, MutByteSpan{tail})) return std::unexpected(VfsError::Io);

    Opt<usize> eocd_rel;
    const auto max_rel = static_cast<usize>(tail_len - kEocdMinBytes);
    for (usize i = max_rel + 1u; i > 0u; --i) {
        const usize off = i - 1u;
        if (ReadLe<u32>(ByteSpan{tail}, off) != kEocdSig) continue;
        const auto comment_len = ReadLe<u16>(ByteSpan{tail}, off + 20u);
        if (comment_len && static_cast<u64>(off) + kEocdMinBytes + static_cast<u64>(*comment_len) == tail_len) {
            eocd_rel = off;
            break;
        }
    }
    if (!eocd_rel) return std::unexpected(VfsError::Corrupt);

    constexpr usize kEocdTotalEntriesOffset = 10u;
    constexpr usize kEocdCdSizeOffset = 12u;
    const u64 eocd_pos = tail_start + static_cast<u64>(*eocd_rel);
    u64 total_entries = ReadLe<u16>(ByteSpan{tail}, *eocd_rel + kEocdTotalEntriesOffset).value_or(0u);
    u64 cd_size = ReadLe<u32>(ByteSpan{tail}, *eocd_rel + kEocdCdSizeOffset).value_or(0u);
    if (auto ok = ReadZip64EocdBounds(source, ByteSpan{tail}, tail_start, eocd_pos, total_entries, cd_size); !ok) {
        return std::unexpected(ok.error());
    }

    if (cd_size > static_cast<u64>(limits.max_directory_bytes)) return std::unexpected(VfsError::TooLarge);
    if (total_entries > static_cast<u64>(limits.max_entries)) return std::unexpected(VfsError::TooLarge);
    return {};
}

// minizip-ng parses DOS timestamps via libc mktime(), which mutates global tzname state.
// Serialize only the tiny header-parse calls; decompression (mz_zip_entry_read) stays fully parallel.
std::mutex& ZipHeaderMutex() noexcept {
    static std::mutex mutex;
    return mutex;
}

struct ByteSourceStream {
    mz_stream base{};
    const io::ByteSource* source = nullptr;
    u64 pos = 0u;
    i32 error = MZ_OK;
};

i32 BsOpen(void* /*stream*/, const char* /*path*/, i32 /*mode*/) {
    return MZ_OK;
}

i32 BsIsOpen(void* stream) {
    auto* bs = static_cast<ByteSourceStream*>(stream);
    return (bs != nullptr && bs->source != nullptr) ? MZ_OK : MZ_OPEN_ERROR;
}

i32 BsRead(void* stream, void* buf, i32 size) {
    auto* bs = static_cast<ByteSourceStream*>(stream);
    if (bs == nullptr || bs->source == nullptr || size < 0) return MZ_PARAM_ERROR;
    if (size == 0) return 0;
    const u64 total = bs->source->size();
    if (bs->pos >= total) return 0;
    const u64 avail = total - bs->pos;
    const auto to_read = static_cast<usize>(std::min<u64>(static_cast<u64>(size), avail));
    const auto got = bs->source->ReadAt(bs->pos, core::MutByteSpan{static_cast<core::byte*>(buf), to_read});
    if (!got) {
        bs->error = MZ_READ_ERROR;
        return MZ_READ_ERROR;
    }
    bs->pos += *got;
    return static_cast<i32>(*got);
}

i32 BsWrite(void* /*stream*/, const void* /*buf*/, i32 /*size*/) {
    return MZ_WRITE_ERROR;
}

i64 BsTell(void* stream) {
    auto* bs = static_cast<ByteSourceStream*>(stream);
    return bs != nullptr ? static_cast<i64>(bs->pos) : MZ_PARAM_ERROR;
}

i32 BsSeek(void* stream, i64 offset, i32 origin) {
    auto* bs = static_cast<ByteSourceStream*>(stream);
    if (bs == nullptr || bs->source == nullptr) return MZ_PARAM_ERROR;
    const i64 total = static_cast<i64>(bs->source->size());
    i64 target = 0;
    switch (origin) {
    case MZ_SEEK_SET:
        target = offset;
        break;
    case MZ_SEEK_CUR:
        target = static_cast<i64>(bs->pos) + offset;
        break;
    case MZ_SEEK_END:
        target = total + offset;
        break;
    default:
        return MZ_SEEK_ERROR;
    }
    if (target < 0 || target > total) return MZ_SEEK_ERROR;
    bs->pos = static_cast<u64>(target);
    return MZ_OK;
}

i32 BsClose(void* /*stream*/) {
    return MZ_OK;
}

i32 BsError(void* stream) {
    auto* bs = static_cast<ByteSourceStream*>(stream);
    return bs != nullptr ? bs->error : MZ_PARAM_ERROR;
}

mz_stream_vtbl kByteSourceVtbl{
    BsOpen, BsIsOpen, BsRead, BsWrite, BsTell, BsSeek, BsClose, BsError, nullptr, nullptr, nullptr, nullptr,
};

struct MzReadSession {
    ByteSourceStream stream{};
    void* zip = nullptr;
    bool open = false;

    explicit MzReadSession(const io::ByteSource& src) {
        stream.base.vtbl = &kByteSourceVtbl;
        stream.source = &src;
    }

    ~MzReadSession() {
        if (zip != nullptr) {
            if (open) mz_zip_close(zip);
            mz_zip_delete(&zip);
        }
    }

    [[nodiscard]] i32 Open() {
        zip = mz_zip_create();
        if (zip == nullptr) return MZ_MEM_ERROR;
        const i32 err = mz_zip_open(zip, &stream, MZ_OPEN_MODE_READ);
        open = (err == MZ_OK);
        return err;
    }
};

struct IndexedEntry {
    i64 cd_offset = 0;
    u64 size = 0u;
    u64 compressed_size = 0u;
    u16 method = MZ_COMPRESS_METHOD_STORE;
};

struct IndexedDirectory {
    io::NameTable names;
    std::vector<IndexedEntry> entries;
};

[[nodiscard]] bool IsUnixSymlink(const mz_zip_file* info) noexcept {
    const u8 host = static_cast<u8>(MZ_HOST_SYSTEM(info->version_madeby));
    if (host != kHostSystemUnix && host != kHostSystemMacos) return false;
    const u16 mode = static_cast<u16>((info->external_fa >> 16u) & 0xFFFFu);
    return (mode & kUnixFileTypeMask) == kUnixSymlinkType;
}

[[nodiscard]] bool IsSupportedMethod(u16 method) noexcept {
    if (method == MZ_COMPRESS_METHOD_STORE || method == MZ_COMPRESS_METHOD_DEFLATE) return true;
#if defined(HAVE_ZSTD)
    if (method == MZ_COMPRESS_METHOD_ZSTD) return true;
#endif
    return false;
}

[[nodiscard]] bool ExceedsLimits(u64 size, u64 comp_size, u64 remaining, const ZipLimits& limits) noexcept {
    return size > limits.max_file_size || size > remaining || size > std::vector<byte>{}.max_size() ||
           (size != 0u && (comp_size == 0u || (size - 1u) / comp_size >= limits.max_ratio));
}

[[nodiscard]] core::Expected<void, VfsError> ValidateAndRecordEntry(void* zip, const ZipLimits& limits, u64& remaining,
                                                                    std::vector<core::Str>& owned_names,
                                                                    std::vector<IndexedEntry>& entries) {
    mz_zip_file* info = nullptr;
    if (mz_zip_entry_get_info(zip, &info) != MZ_OK || info == nullptr) {
        return std::unexpected(VfsError::Corrupt);
    }
    if ((info->flag & MZ_ZIP_FLAG_ENCRYPTED) != 0u) return std::unexpected(VfsError::Denied);
    if (!IsSupportedMethod(info->compression_method)) return std::unexpected(VfsError::Corrupt);
    if (info->disk_number != 0u || info->uncompressed_size < 0 || info->compressed_size < 0) {
        return std::unexpected(VfsError::Corrupt);
    }
    if (IsUnixSymlink(info)) return {};

    const core::StrView name{info->filename != nullptr ? info->filename : "", info->filename_size};
    const u64 uncomp = static_cast<u64>(info->uncompressed_size);
    const u64 comp = static_cast<u64>(info->compressed_size);
    if (name.ends_with('/')) {
        if (!io::NormalizeDirectory(name)) return std::unexpected(VfsError::InvalidPath);
        return uncomp == 0u ? core::Expected<void, VfsError>{} : std::unexpected(VfsError::Corrupt);
    }
    if (name.empty() || name.size() > io::kMaxPathSize) return std::unexpected(VfsError::InvalidPath);
    if (info->compression_method == MZ_COMPRESS_METHOD_STORE && comp != uncomp) {
        return std::unexpected(VfsError::Corrupt);
    }
    if (ExceedsLimits(uncomp, comp, remaining, limits)) return std::unexpected(VfsError::TooLarge);
    remaining -= uncomp;
    entries.push_back(IndexedEntry{mz_zip_get_entry(zip), uncomp, comp, info->compression_method});
    owned_names.emplace_back(name);
    return {};
}

[[nodiscard]] core::Expected<IndexedDirectory, VfsError> IndexArchive(const io::ByteSource& source,
                                                                      const ZipLimits& limits) {
    if (auto bounds_ok = PrecheckCentralDirectoryBounds(source, limits); !bounds_ok) {
        return std::unexpected(bounds_ok.error());
    }

    MzReadSession session(source);
    if (session.Open() != MZ_OK) return std::unexpected(VfsError::Corrupt);

    u64 entry_count = 0;
    if (mz_zip_get_number_entry(session.zip, &entry_count) != MZ_OK) return std::unexpected(VfsError::Corrupt);
    if (entry_count > limits.max_entries) return std::unexpected(VfsError::TooLarge);

    u32 disk_num = 0;
    if (mz_zip_get_disk_number_with_cd(session.zip, &disk_num) != MZ_OK || disk_num != 0u) {
        return std::unexpected(VfsError::Corrupt);
    }

    std::vector<core::Str> owned_names;
    std::vector<IndexedEntry> entries;
    owned_names.reserve(static_cast<usize>(entry_count));
    entries.reserve(static_cast<usize>(entry_count));

    if (entry_count == 0u) {
        auto table = io::NameTable::Build(std::vector<core::StrView>{});
        if (!table) return std::unexpected(table.error());
        return IndexedDirectory{std::move(*table), std::move(entries)};
    }

    u64 remaining = limits.max_total_size;
    i32 err = MZ_OK;
    {
        std::scoped_lock lock(ZipHeaderMutex());
        err = mz_zip_goto_first_entry(session.zip);
    }
    u64 seen = 0u;
    while (err == MZ_OK) {
        ++seen;
        if (auto ok = ValidateAndRecordEntry(session.zip, limits, remaining, owned_names, entries); !ok) {
            return std::unexpected(ok.error());
        }
        std::scoped_lock lock(ZipHeaderMutex());
        err = mz_zip_goto_next_entry(session.zip);
    }
    if (err != MZ_END_OF_LIST || seen != entry_count) return std::unexpected(VfsError::Corrupt);

    std::vector<core::StrView> name_views;
    name_views.reserve(owned_names.size());
    for (const auto& s : owned_names) name_views.emplace_back(s);
    auto table = io::NameTable::Build(name_views);
    if (!table) return std::unexpected(table.error());
    return IndexedDirectory{std::move(*table), std::move(entries)};
}

[[nodiscard]] core::Expected<std::unique_ptr<io::ByteSource>, VfsError>
OpenStoredEntry(const std::shared_ptr<const io::ByteSource>& source, MzReadSession& session, const IndexedEntry& item) {
    const u64 data_offset = session.stream.pos;
    const auto data_end = CheckedAdd(data_offset, item.size);
    if (!data_end || *data_end > source->size()) {
        (void)mz_zip_entry_close(session.zip);
        return std::unexpected(VfsError::Corrupt);
    }

    // Bounded 64 KiB streaming full-entry CRC32 pre-verification (zero full-file RAM buffer).
    const usize buf_bytes = static_cast<usize>(std::min<u64>(item.size, static_cast<u64>(kStoreVerifyChunkBytes)));
    std::vector<core::byte> verify_buf(buf_bytes);
    u64 remaining = item.size;
    while (remaining > 0u) {
        const auto chunk = static_cast<i32>(std::min<u64>(remaining, static_cast<u64>(verify_buf.size())));
        const i32 got = mz_zip_entry_read(session.zip, verify_buf.data(), chunk);
        if (got <= 0) {
            (void)mz_zip_entry_close(session.zip);
            return std::unexpected(session.stream.error != MZ_OK ? VfsError::Io : VfsError::Corrupt);
        }
        remaining -= static_cast<u64>(got);
    }
    core::byte spill{};
    const i32 extra = mz_zip_entry_read(session.zip, &spill, 1);
    const i32 close_err = mz_zip_entry_close(session.zip);
    if (extra != 0 || close_err != MZ_OK) return std::unexpected(VfsError::Corrupt);
    return std::make_unique<SharedSliceSource>(source, data_offset, item.size);
}

[[nodiscard]] core::Expected<std::unique_ptr<io::ByteSource>, VfsError> OpenCompressedEntry(MzReadSession& session,
                                                                                            const IndexedEntry& item) {
    std::vector<core::byte> bytes(static_cast<usize>(item.size));
    usize total_read = 0u;
    while (total_read < bytes.size()) {
        const auto chunk = static_cast<i32>(
            std::min<usize>(bytes.size() - total_read, static_cast<usize>(std::numeric_limits<i32>::max())));
        const i32 got = mz_zip_entry_read(session.zip, bytes.data() + total_read, chunk);
        if (got <= 0) {
            (void)mz_zip_entry_close(session.zip);
            return std::unexpected(session.stream.error != MZ_OK ? VfsError::Io : VfsError::Corrupt);
        }
        total_read += static_cast<usize>(got);
    }
    core::byte spill{};
    const i32 extra = mz_zip_entry_read(session.zip, &spill, 1);
    const i32 close_err = mz_zip_entry_close(session.zip);
    if (extra != 0 || close_err != MZ_OK) return std::unexpected(VfsError::Corrupt);
    return std::make_unique<io::MemorySource>(std::move(bytes));
}

class ZipMount final : public io::Mount {
public:
    ZipMount(std::shared_ptr<const io::ByteSource> source, IndexedDirectory directory)
        : m_source(std::move(source)), m_directory(std::move(directory)) {}

    core::Expected<io::EntryInfo, VfsError> Stat(core::StrView path) const override {
        if (const auto i = m_directory.names.find(path)) return io::EntryInfo{m_directory.entries[*i].size, false};
        if (m_directory.names.IsDirectory(path)) return io::EntryInfo{0, true};
        return std::unexpected(VfsError::NotFound);
    }

    core::Expected<std::unique_ptr<io::ByteSource>, VfsError> Open(core::StrView path) const override {
        const auto i = m_directory.names.find(path);
        if (!i) return std::unexpected(VfsError::NotFound);
        const auto& item = m_directory.entries[*i];

        MzReadSession session(*m_source);
        if (session.Open() != MZ_OK) return std::unexpected(VfsError::Corrupt);
        {
            std::scoped_lock lock(ZipHeaderMutex());
            if (mz_zip_goto_entry(session.zip, item.cd_offset) != MZ_OK) return std::unexpected(VfsError::Corrupt);
            if (mz_zip_entry_read_open(session.zip, 0, nullptr) != MZ_OK) return std::unexpected(VfsError::Corrupt);
        }

        if (item.method == MZ_COMPRESS_METHOD_STORE) {
            return OpenStoredEntry(m_source, session, item);
        }
        return OpenCompressedEntry(session, item);
    }

    core::Expected<std::vector<io::DirEntry>, VfsError> List(core::StrView path) const override {
        return m_directory.names.List(path);
    }

private:
    std::shared_ptr<const io::ByteSource> m_source;
    IndexedDirectory m_directory;
};

} // namespace

core::Expected<std::shared_ptr<const io::Mount>, VfsError> MakeZipMount(std::shared_ptr<const io::ByteSource> source,
                                                                        ZipLimits limits) {
    if (!source) return std::unexpected(VfsError::Io);
    auto index = IndexArchive(*source, limits);
    if (!index) return std::unexpected(index.error());
    return std::make_shared<const ZipMount>(std::move(source), std::move(*index));
}

} // namespace io
