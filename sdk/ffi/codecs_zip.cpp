#include <bof3/abi/mod_archive.h>
#include <engine/core/zip/writer.hpp>

#include "codecs_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <utility>
#include <vector>

namespace {

constexpr core::usize kDefaultChunkBytes = 65536u;
constexpr core::u64 kEocdMinBytes = 22u;
constexpr core::u64 kMaxCommentBytes = 65535u;
constexpr core::u32 kEocdSig = 0x06054B50u;
constexpr core::usize kEocdEntriesOff = 10u;
constexpr core::usize kEocdCdSizeOff = 12u;
constexpr core::usize kEocdCommentOff = 20u;
constexpr core::u16 kUnixSymlinkMask = 0170000u;
constexpr core::u16 kUnixSymlinkType = 0120000u;
constexpr core::u32 kUnixModeShift = 16u;
constexpr core::u32 kLow16Mask = 0xFFFFu;
constexpr core::u8 kHostUnix = 3u;
constexpr core::u8 kHostMac = 19u;
constexpr core::u32 kDefaultMaxEntries = 1000000u;
constexpr core::u64 kDefaultMaxBytes = static_cast<core::u64>(std::numeric_limits<core::u64>::max());
constexpr core::usize kByteShift1 = 8u;
constexpr core::usize kByteShift2 = 16u;
constexpr core::usize kByteShift3 = 24u;
constexpr core::u32 kDefaultAlign = 16u;
constexpr core::usize kMaxEntryPathBytes = 4096u;
constexpr core::usize kByteIndex3 = 3u;

[[nodiscard]] core::u16 ReadLe16(const core::u8* p) noexcept {
    return static_cast<core::u16>(p[0]) | static_cast<core::u16>(static_cast<core::u16>(p[1]) << kByteShift1);
}

[[nodiscard]] core::u32 ReadLe32(const core::u8* p) noexcept {
    return static_cast<core::u32>(p[0]) | (static_cast<core::u32>(p[1]) << kByteShift1) |
           (static_cast<core::u32>(p[2]) << kByteShift2) | (static_cast<core::u32>(p[kByteIndex3]) << kByteShift3);
}

std::mutex& ZipMutex() noexcept {
    static std::mutex mutex;
    return mutex;
}

struct ReaderStream {
    mz_stream base{};
    bof3_byte_reader_t reader{};
    core::u64 pos = 0u;
    core::i32 err = MZ_OK;
};

core::i32 RsRead(void* stream, void* buf, core::i32 size) {
    auto* rs = static_cast<ReaderStream*>(stream);
    if (rs == nullptr || rs->reader.read_at == nullptr || size < 0) return MZ_PARAM_ERROR;
    if (size == 0 || rs->pos >= rs->reader.total_size) return 0;
    const core::usize want =
        static_cast<core::usize>(std::min<core::u64>(static_cast<core::u64>(size), rs->reader.total_size - rs->pos));
    core::usize got = 0u;
    const bof3_status_t st = rs->reader.read_at(rs->reader.userdata, rs->pos, static_cast<core::u8*>(buf), want, &got);
    if (st != BOF3_STATUS_OK || got > want) {
        rs->err = MZ_READ_ERROR;
        return MZ_READ_ERROR;
    }
    rs->pos += got;
    return static_cast<core::i32>(got);
}

core::i32 RsSeek(void* stream, core::i64 offset, core::i32 origin) {
    auto* rs = static_cast<ReaderStream*>(stream);
    if (rs == nullptr) return MZ_PARAM_ERROR;
    const core::u64 total = rs->reader.total_size;
    core::u64 anchor = 0u;
    switch (origin) {
    case MZ_SEEK_SET:
        anchor = 0u;
        break;
    case MZ_SEEK_CUR:
        anchor = rs->pos;
        break;
    case MZ_SEEK_END:
        anchor = total;
        break;
    default:
        return MZ_SEEK_ERROR;
    }
    if (offset >= 0) {
        const auto delta = static_cast<core::u64>(offset);
        if (delta > total - anchor) return MZ_SEEK_ERROR;
        rs->pos = anchor + delta;
        return MZ_OK;
    }
    const core::u64 back = static_cast<core::u64>(-(offset + 1)) + 1u;
    if (back > anchor) return MZ_SEEK_ERROR;
    rs->pos = anchor - back;
    return MZ_OK;
}

mz_stream_vtbl kReaderVtbl{
    [](void*, const char*, core::i32) -> core::i32 { return MZ_OK; },
    [](void* s) -> core::i32 { return s != nullptr ? MZ_OK : MZ_OPEN_ERROR; },
    RsRead,
    [](void*, const void*, core::i32) -> core::i32 { return MZ_WRITE_ERROR; },
    [](void* s) -> core::i64 { return s != nullptr ? static_cast<core::i64>(static_cast<ReaderStream*>(s)->pos) : 0; },
    RsSeek,
    [](void*) -> core::i32 { return MZ_OK; },
    [](void* s) -> core::i32 { return s != nullptr ? static_cast<ReaderStream*>(s)->err : MZ_PARAM_ERROR; },
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

struct ZipEntryRecord {
    core::Str path;
    core::i64 cd_offset = 0;
    bof3_zip_compression_t compression = BOF3_ZIP_COMPRESSION_STORE;
    core::u32 crc32 = 0u;
    core::u64 compressed_size = 0u;
    core::u64 uncompressed_size = 0u;
};

[[nodiscard]] void* AllocWith(const bof3_abi_allocator_t* alloc, bool has_alloc, core::usize size) noexcept {
    if (has_alloc && alloc->allocate != nullptr) {
        return alloc->allocate(alloc->userdata, size, kDefaultAlign);
    }
    return std::malloc(size);
}

void FreeWith(const bof3_abi_allocator_t* alloc, bool has_alloc, void* ptr) noexcept {
    if (ptr == nullptr) return;
    if (has_alloc && alloc->release != nullptr) {
        alloc->release(alloc->userdata, ptr);
        return;
    }
    std::free(ptr);
}

[[nodiscard]] bof3_status_t PrecheckEocd(const bof3_byte_reader_t& reader, core::u32 max_entries) {
    if (reader.total_size < kEocdMinBytes) return BOF3_STATUS_CORRUPT_DATA;
    const core::u64 tail_len = std::min<core::u64>(reader.total_size, kEocdMinBytes + kMaxCommentBytes);
    std::vector<core::u8> tail(static_cast<core::usize>(tail_len));
    core::usize got = 0u;
    if (reader.read_at(reader.userdata, reader.total_size - tail_len, tail.data(), tail.size(), &got) !=
            BOF3_STATUS_OK ||
        got != tail.size()) {
        return BOF3_STATUS_IO_ERROR;
    }
    for (core::usize i = static_cast<core::usize>(tail_len - kEocdMinBytes) + 1u; i > 0u; --i) {
        const core::usize off = i - 1u;
        if (ReadLe32(tail.data() + off) != kEocdSig) continue;
        const core::u16 comment_len = ReadLe16(tail.data() + off + kEocdCommentOff);
        if (static_cast<core::u64>(off) + kEocdMinBytes + static_cast<core::u64>(comment_len) != tail_len) continue;
        const core::u16 entries = ReadLe16(tail.data() + off + kEocdEntriesOff);
        const core::u32 cd_size = ReadLe32(tail.data() + off + kEocdCdSizeOff);
        if (cd_size > reader.total_size) return BOF3_STATUS_CORRUPT_DATA;
        if (entries > max_entries) return BOF3_STATUS_INVALID_ARGUMENT;
        return BOF3_STATUS_OK;
    }
    return BOF3_STATUS_CORRUPT_DATA;
}

[[nodiscard]] bool IsSymlink(const mz_zip_file& info) noexcept {
    const auto host = static_cast<core::u8>(info.version_madeby >> kByteShift1);
    if (host != kHostUnix && host != kHostMac) return false;
    const auto mode = static_cast<core::u16>((info.external_fa >> kUnixModeShift) & kLow16Mask);
    return (mode & kUnixSymlinkMask) == kUnixSymlinkType;
}

[[nodiscard]] bool ValidCompression(bof3_zip_compression_t method) noexcept {
    return method == BOF3_ZIP_COMPRESSION_STORE || method == BOF3_ZIP_COMPRESSION_DEFLATE ||
           method == BOF3_ZIP_COMPRESSION_ZSTD;
}

} // namespace

struct bof3_zip_reader {
    bof3_abi_allocator_t allocator{};
    bool has_allocator = false;
    bof3_byte_reader_t source{};
    std::vector<ZipEntryRecord> entries;
    ankerl::unordered_dense::map<core::Str, core::u32> by_path;
};

struct bof3_zip_writer {
    bof3_abi_allocator_t allocator{};
    bool has_allocator = false;
    bof3_zip_compression_t default_compression = BOF3_ZIP_COMPRESSION_DEFLATE;
    std::vector<core::Str> paths;
    std::vector<std::vector<core::byte>> payloads;
    std::vector<io::ZipCompression> methods;
    std::vector<core::byte> finished;
    bool is_finished = false;
};

namespace {

[[nodiscard]] bof3_status_t ScanReaderDirectory(const bof3_zip_reader_options_t& opts,
                                                std::vector<ZipEntryRecord>& out_entries,
                                                ankerl::unordered_dense::map<core::Str, core::u32>& out_map) {
    const core::u32 max_entries = opts.max_entries == 0u ? kDefaultMaxEntries : opts.max_entries;
    const core::u64 max_entry_bytes = opts.max_entry_bytes == 0u ? kDefaultMaxBytes : opts.max_entry_bytes;
    const core::u64 max_total_bytes = opts.max_total_bytes == 0u ? kDefaultMaxBytes : opts.max_total_bytes;

    if (const bof3_status_t pre = PrecheckEocd(opts.source, max_entries); pre != BOF3_STATUS_OK) return pre;

    ReaderStream stream{};
    stream.base.vtbl = &kReaderVtbl;
    stream.reader = opts.source;

    const std::scoped_lock lock(ZipMutex());
    void* zip = mz_zip_create();
    if (zip == nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
    if (mz_zip_open(zip, &stream, MZ_OPEN_MODE_READ) != MZ_OK) {
        mz_zip_delete(&zip);
        return BOF3_STATUS_CORRUPT_DATA;
    }

    core::u64 total_bytes = 0u;
    bof3_status_t status = BOF3_STATUS_OK;
    for (core::i32 err = mz_zip_goto_first_entry(zip); err == MZ_OK; err = mz_zip_goto_next_entry(zip)) {
        mz_zip_file* info = nullptr;
        if (mz_zip_entry_get_info(zip, &info) != MZ_OK || info == nullptr || info->filename == nullptr) {
            status = BOF3_STATUS_CORRUPT_DATA;
            break;
        }
        if (IsSymlink(*info) || mz_zip_entry_is_dir(zip) == MZ_OK) continue;
        const core::StrView path{info->filename};
        if (path.size() > kMaxEntryPathBytes || !codecs_abi::IsConfinedPath(path)) {
            status = BOF3_STATUS_CORRUPT_DATA;
            break;
        }
        const auto uncomp = static_cast<core::u64>(std::max<core::i64>(0, info->uncompressed_size));
        if (out_entries.size() >= max_entries || uncomp > max_entry_bytes ||
            uncomp > std::numeric_limits<core::u64>::max() - total_bytes || total_bytes + uncomp > max_total_bytes) {
            status = BOF3_STATUS_INVALID_ARGUMENT;
            break;
        }
        total_bytes += uncomp;
        const auto idx = static_cast<core::u32>(out_entries.size());
        ZipEntryRecord rec{};
        rec.path.assign(path);
        rec.cd_offset = mz_zip_get_entry(zip);
        rec.compression = static_cast<bof3_zip_compression_t>(info->compression_method);
        rec.crc32 = info->crc;
        rec.compressed_size = static_cast<core::u64>(std::max<core::i64>(0, info->compressed_size));
        rec.uncompressed_size = uncomp;
        out_map.insert_or_assign(rec.path, idx);
        out_entries.push_back(std::move(rec));
    }

    mz_zip_close(zip);
    mz_zip_delete(&zip);
    return status;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_archive_detect_kind(bof3_str_view_t filename, bof3_bytes_view_t prefix,
                                                     bof3_archive_kind_t* out_kind) {
    if (out_kind == nullptr || !codecs_abi::ValidStrView(filename) || !codecs_abi::ValidView(prefix)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    *out_kind = BOF3_ARCHIVE_KIND_UNKNOWN;
    const core::StrView name = codecs_abi::ToStrView(filename);
    const core::ByteSpan bytes = codecs_abi::ToByteSpan(prefix);
    const bool magic = bytes.empty() || codecs_abi::HasZipMagic(bytes);
    if (codecs_abi::EndsWithIgnoreCaseAscii(name, ".zip") && magic) {
        *out_kind = BOF3_ARCHIVE_KIND_ZIP;
        return BOF3_STATUS_OK;
    }
    if (codecs_abi::EndsWithIgnoreCaseAscii(name, ".pk4") && magic) {
        *out_kind = BOF3_ARCHIVE_KIND_LEGACY_ALIAS;
        return BOF3_STATUS_OK;
    }
    if (name.empty() && !bytes.empty() && codecs_abi::HasZipMagic(bytes)) {
        *out_kind = BOF3_ARCHIVE_KIND_ZIP;
    }
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_zip_reader_open(const bof3_zip_reader_options_t* options,
                                                 bof3_zip_reader_t** out_reader) {
    if (options == nullptr || out_reader == nullptr || !codecs_abi::HeaderOk(&options->header, sizeof(*options)) ||
        !codecs_abi::HeaderOk(&options->source.header, sizeof(options->source)) || options->source.read_at == nullptr) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    *out_reader = nullptr;
    if ((options->flags & ~BOF3_ZIP_READER_FLAG_ALLOW_LEGACY_EXT) != 0u) return BOF3_STATUS_UNSUPPORTED;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        std::vector<ZipEntryRecord> entries;
        ankerl::unordered_dense::map<core::Str, core::u32> by_path;
        if (const bof3_status_t st = ScanReaderDirectory(*options, entries, by_path); st != BOF3_STATUS_OK) return st;

        const bool has_alloc = options->allocator != nullptr &&
                               codecs_abi::HeaderOk(&options->allocator->header, sizeof(*options->allocator));
        void* mem = AllocWith(options->allocator, has_alloc, sizeof(bof3_zip_reader_t));
        if (mem == nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
        auto* reader = new (mem) bof3_zip_reader_t{};
        if (has_alloc) reader->allocator = *options->allocator;
        reader->has_allocator = has_alloc;
        reader->source = options->source;
        reader->entries = std::move(entries);
        reader->by_path = std::move(by_path);
        *out_reader = reader;
        return BOF3_STATUS_OK;
    });
}

void BOF3_ABI_CALL bof3_zip_reader_close(bof3_zip_reader_t* reader) {
    if (reader == nullptr) return;
    const bof3_abi_allocator_t alloc = reader->allocator;
    const bool has_alloc = reader->has_allocator;
    reader->~bof3_zip_reader_t();
    FreeWith(&alloc, has_alloc, reader);
}

bof3_status_t BOF3_ABI_CALL bof3_zip_reader_entry_count(const bof3_zip_reader_t* reader, core::u32* out_count) {
    if (reader == nullptr || out_count == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    *out_count = static_cast<core::u32>(reader->entries.size());
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_zip_reader_entry_info(const bof3_zip_reader_t* reader, core::u32 index,
                                                       bof3_zip_entry_info_t* out_info) {
    if (reader == nullptr || out_info == nullptr || !codecs_abi::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (index >= reader->entries.size()) return BOF3_STATUS_NOT_FOUND;
    const ZipEntryRecord& rec = reader->entries[index];
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->header = codecs_abi::MakeHeader(sizeof(*out_info));
    out_info->compression = rec.compression;
    out_info->crc32 = rec.crc32;
    out_info->compressed_size = rec.compressed_size;
    out_info->uncompressed_size = rec.uncompressed_size;
    out_info->path = {rec.path.data(), rec.path.size()};
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_zip_reader_find_entry(const bof3_zip_reader_t* reader, bof3_str_view_t path,
                                                       core::u32* out_index, bof3_zip_entry_info_t* out_info) {
    if (reader == nullptr || out_index == nullptr || !codecs_abi::ValidStrView(path)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::Str norm = codecs_abi::NormalizePath(codecs_abi::ToStrView(path));
    const auto it = reader->by_path.find(norm);
    if (it == reader->by_path.end()) return BOF3_STATUS_NOT_FOUND;
    *out_index = it->second;
    if (out_info != nullptr) return bof3_zip_reader_entry_info(reader, it->second, out_info);
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_zip_reader_extract_entry(const bof3_zip_reader_t* reader, core::u32 index,
                                                          bof3_mut_bytes_view_t out_data, core::usize* out_required) {
    if (reader == nullptr || out_required == nullptr || !codecs_abi::ValidMutView(out_data)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (index >= reader->entries.size()) return BOF3_STATUS_NOT_FOUND;
    const ZipEntryRecord& rec = reader->entries[index];
    if (rec.uncompressed_size > std::numeric_limits<core::usize>::max()) return BOF3_STATUS_UNSUPPORTED;
    const auto needed = static_cast<core::usize>(rec.uncompressed_size);
    *out_required = needed;
    if (out_data.data == nullptr || out_data.size < needed) return BOF3_STATUS_BUFFER_TOO_SMALL;
    if (needed == 0u) return BOF3_STATUS_OK;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        ReaderStream stream{};
        stream.base.vtbl = &kReaderVtbl;
        stream.reader = reader->source;
        const std::scoped_lock lock(ZipMutex());
        void* zip = mz_zip_create();
        if (zip == nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
        if (mz_zip_open(zip, &stream, MZ_OPEN_MODE_READ) != MZ_OK) {
            mz_zip_delete(&zip);
            return BOF3_STATUS_CORRUPT_DATA;
        }
        bof3_status_t status = BOF3_STATUS_OK;
        if (mz_zip_goto_entry(zip, rec.cd_offset) != MZ_OK || mz_zip_entry_read_open(zip, 0, nullptr) != MZ_OK) {
            status = BOF3_STATUS_CORRUPT_DATA;
        } else {
            core::usize done = 0u;
            while (done < needed) {
                const core::usize chunk = std::min(kDefaultChunkBytes, needed - done);
                const core::i32 got = mz_zip_entry_read(zip, out_data.data + done, static_cast<core::i32>(chunk));
                if (got <= 0) {
                    status = BOF3_STATUS_CORRUPT_DATA;
                    break;
                }
                done += static_cast<core::usize>(got);
            }
            if (status == BOF3_STATUS_OK && mz_zip_entry_close(zip) != MZ_OK) status = BOF3_STATUS_CORRUPT_DATA;
        }
        mz_zip_close(zip);
        mz_zip_delete(&zip);
        return status;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_zip_writer_open(const bof3_zip_writer_options_t* options,
                                                 bof3_zip_writer_t** out_writer) {
    if (options == nullptr || out_writer == nullptr || !codecs_abi::HeaderOk(&options->header, sizeof(*options))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (!ValidCompression(options->default_compression)) return BOF3_STATUS_UNSUPPORTED;
    *out_writer = nullptr;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const bool has_alloc = options->allocator != nullptr &&
                               codecs_abi::HeaderOk(&options->allocator->header, sizeof(*options->allocator));
        void* mem = AllocWith(options->allocator, has_alloc, sizeof(bof3_zip_writer_t));
        if (mem == nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
        auto* writer = new (mem) bof3_zip_writer_t{};
        if (has_alloc) writer->allocator = *options->allocator;
        writer->has_allocator = has_alloc;
        writer->default_compression = options->default_compression;
        *out_writer = writer;
        return BOF3_STATUS_OK;
    });
}

void BOF3_ABI_CALL bof3_zip_writer_close(bof3_zip_writer_t* writer) {
    if (writer == nullptr) return;
    const bof3_abi_allocator_t alloc = writer->allocator;
    const bool has_alloc = writer->has_allocator;
    writer->~bof3_zip_writer_t();
    FreeWith(&alloc, has_alloc, writer);
}

bof3_status_t BOF3_ABI_CALL bof3_zip_writer_add_entry(bof3_zip_writer_t* writer, bof3_str_view_t path,
                                                      bof3_bytes_view_t payload, bof3_zip_compression_t compression) {
    if (writer == nullptr || !codecs_abi::ValidStrView(path) || !codecs_abi::ValidView(payload)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (writer->is_finished) return BOF3_STATUS_INVALID_STATE;
    const core::Str norm = codecs_abi::NormalizePath(codecs_abi::ToStrView(path));
    if (!codecs_abi::IsConfinedPath(norm)) return BOF3_STATUS_INVALID_ARGUMENT;
    if (!ValidCompression(compression)) return BOF3_STATUS_UNSUPPORTED;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan span = codecs_abi::ToByteSpan(payload);
        writer->paths.push_back(norm);
        writer->payloads.emplace_back(span.begin(), span.end());
        writer->methods.push_back(static_cast<io::ZipCompression>(static_cast<core::u16>(compression)));
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_zip_writer_finish(bof3_zip_writer_t* writer, bof3_mut_bytes_view_t out_zip,
                                                   core::usize* out_required) {
    if (writer == nullptr || out_required == nullptr || !codecs_abi::ValidMutView(out_zip)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        if (!writer->is_finished) {
            std::vector<io::ZipWriteEntry> entries;
            entries.reserve(writer->paths.size());
            for (core::usize i = 0u; i < writer->paths.size(); ++i) {
                entries.push_back(io::ZipWriteEntry{
                    .path = writer->paths[i],
                    .data = core::ByteSpan{writer->payloads[i]},
                    .compression = writer->methods[i],
                });
            }
            auto zip_bytes = io::WriteZipBytes(core::Span<io::ZipWriteEntry>{entries});
            if (!zip_bytes) return BOF3_STATUS_INTERNAL_ERROR;
            writer->finished = std::move(*zip_bytes);
            writer->is_finished = true;
        }
        *out_required = writer->finished.size();
        if (out_zip.data == nullptr || out_zip.size < writer->finished.size()) return BOF3_STATUS_BUFFER_TOO_SMALL;
        if (!writer->finished.empty()) std::memcpy(out_zip.data, writer->finished.data(), writer->finished.size());
        return BOF3_STATUS_OK;
    });
}

} // extern "C"
