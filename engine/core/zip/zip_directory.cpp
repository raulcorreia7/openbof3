#include "zip_directory.hpp"

#include <engine/core/bytes.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>

namespace io::zip {
namespace {

using namespace core;
using core::LoadLe;
using io::ByteSource;
using io::VfsError;

constexpr auto kCorrupt = std::unexpected(VfsError::Corrupt);
constexpr auto kTooLarge = std::unexpected(VfsError::TooLarge);

constexpr u32 kSigCentralHeader = 0x02014B50u;
constexpr u32 kSigLocalHeader = 0x04034B50u;
constexpr u32 kSigEocd = 0x06054B50u;
constexpr u32 kSigZip64Eocd = 0x06064B50u;
constexpr u32 kSigZip64Locator = 0x07064B50u;
constexpr u16 kMethodStored = 0u;
constexpr u16 kMethodDeflate = 8u;
#if defined(ENGINE_ZIP_HAS_ZSTD)
constexpr u16 kMethodZstd = 93u;
#endif
constexpr u16 kFlagEncrypted = 1u;
constexpr u16 kFlagDataDescriptor = 8u;
constexpr u16 kMultiDiskSentinel = 0xFFFFu;
constexpr usize kCentralHeaderBytes = 46u;
constexpr u64 kZip64SizeBias = 12u;
constexpr u16 kUnixFileTypeMask = 0170000u;
constexpr u16 kUnixSymlinkType = 0120000u;
constexpr usize kExternalAttrCreatorByte = 5u;

// PKWARE APPNOTE field offsets (bytes from record start).
constexpr usize kLocDiskOff = 4u, kLocZip64Off = 8u, kLocTotalDisksOff = 16u;
constexpr usize kZ64SizeOff = 4u, kZ64DiskOff = 16u, kZ64DiskEntriesOff = 24u;
constexpr usize kZ64EntriesOff = 32u, kZ64CdSizeOff = 40u, kZ64CdOff = 48u;
constexpr usize kEocdDiskOff = 4u, kEocdDiskEntriesOff = 8u, kEocdEntriesOff = 10u;
constexpr usize kEocdCdSizeOff = 12u, kEocdCdOff = 16u, kEocdCommentLenOff = 20u;
constexpr usize kLocalFlagsOff = 6u, kLocalMethodOff = 8u, kLocalCrcOff = 14u;
constexpr usize kLocalCompSizeOff = 18u, kLocalSizeOff = 22u, kLocalNameLenOff = 26u;
constexpr usize kCdCrcOff = 16u, kCdCompSizeOff = 20u, kCdSizeOff = 24u;
constexpr usize kCdCommentLenOff = 32u, kCdDiskStartOff = 34u, kCdLocalOff = 42u;

struct DirectoryLocation {
    u64 offset;
    u64 size;
    u64 count;
};

constexpr bool Fits(u64 end, u64 offset, u64 size) noexcept {
    return offset <= end && size <= end - offset;
}

template <usize N> std::expected<std::array<byte, N>, VfsError> ReadRecord(const ByteSource& source, u64 offset) {
    std::array<byte, N> data;
    if (!Fits(source.size(), offset, N)) return kCorrupt;
    if (!io::ReadExact(source, offset, data)) return std::unexpected(VfsError::Io);
    return data;
}

std::expected<DirectoryLocation, VfsError> ReadZip64Directory(const ByteSource& source, const byte* locator,
                                                              u64& boundary) {
    if (LoadLe<u32>(locator + kLocDiskOff) != 0 || LoadLe<u32>(locator + kLocTotalDisksOff) != 1) return kCorrupt;
    const auto offset = LoadLe<u64>(locator + kLocZip64Off);
    const auto extended = ReadRecord<56>(source, offset);
    if (!extended) return std::unexpected(extended.error());
    const auto* data = extended->data();
    if (LoadLe<u32>(data) != kSigZip64Eocd || !Fits(boundary, offset, extended->size()) ||
        LoadLe<u64>(data + kZ64SizeOff) != boundary - offset - kZip64SizeBias || LoadLe<u64>(data + kZ64DiskOff) != 0 ||
        LoadLe<u64>(data + kZ64DiskEntriesOff) != LoadLe<u64>(data + kZ64EntriesOff))
        return kCorrupt;
    boundary = offset;
    return DirectoryLocation{LoadLe<u64>(data + kZ64CdOff), LoadLe<u64>(data + kZ64CdSizeOff),
                             LoadLe<u64>(data + kZ64EntriesOff)};
}

// PKWARE APPNOTE 4.3.14-16. The locator immediately precedes the ordinary
// trailer. A classic archive with exactly 65,535 entries can lack a locator.
std::expected<DirectoryLocation, VfsError> LocateDirectory(const ByteSource& source) {
    constexpr usize kTrailerSize = 22;
    constexpr usize kLocatorSize = 20;
    constexpr usize kMaxTail = kTrailerSize + kLocatorSize + 65535;
    if (source.size() < kTrailerSize) return kCorrupt;
    const auto tail_size = static_cast<usize>(std::min<u64>(source.size(), kMaxTail));
    const u64 first = source.size() - tail_size;
    std::vector<byte> tail(tail_size);
    if (!io::ReadExact(source, first, tail)) return std::unexpected(VfsError::Io);

    for (usize pos = tail.size() - kTrailerSize + 1; pos-- > 0;) {
        const auto* end = tail.data() + pos;
        if (LoadLe<u32>(end) != kSigEocd || pos + kTrailerSize + LoadLe<u16>(end + kEocdCommentLenOff) != tail.size())
            continue;
        if (LoadLe<u32>(end + kEocdDiskOff) != 0 ||
            LoadLe<u16>(end + kEocdDiskEntriesOff) != LoadLe<u16>(end + kEocdEntriesOff))
            return kCorrupt;
        auto boundary = first + pos;
        DirectoryLocation result{LoadLe<u32>(end + kEocdCdOff), LoadLe<u32>(end + kEocdCdSizeOff),
                                 LoadLe<u16>(end + kEocdEntriesOff)};
        if (pos >= kLocatorSize && LoadLe<u32>(end - kLocatorSize) == kSigZip64Locator) {
            boundary -= kLocatorSize;
            const auto zip64 = ReadZip64Directory(source, end - kLocatorSize, boundary);
            if (!zip64) return std::unexpected(zip64.error());
            result = *zip64;
        }
        if (!Fits(boundary, result.offset, result.size) || result.count > result.size / kCentralHeaderBytes)
            return kCorrupt;
        return result;
    }
    return kCorrupt;
}

// APPNOTE 4.5.3. Only sentinel fields consume values from the ZIP64 record,
// in fixed order. Disk zero is the sole supported volume.
bool ExpandSizes(std::span<const byte> extras, Entry& item, u16 disk) {
    constexpr auto kMarker = std::numeric_limits<u32>::max();
    if (item.size != kMarker && item.compressed_size != kMarker && item.offset != kMarker && disk == 0) return true;
    core::ByteReader fields(extras);
    while (fields.Remaining() > 0) {
        const auto tag = fields.Le<u16>();
        const auto length = fields.Le<u16>();
        if (!tag || !length) return false;
        const auto payload = fields.Take(*length);
        if (!payload) return false;
        if (*tag != 1) continue;
        core::ByteReader sizes(*payload);
        for (auto* value : {&item.size, &item.compressed_size, &item.offset}) {
            if (*value != kMarker) continue;
            const auto wide = sizes.Le<u64>();
            if (!wide) return false;
            *value = *wide;
        }
        return disk == 0 || (disk == kMultiDiskSentinel && sizes.Le<u32>() == 0u);
    }
    return false;
}

bool LocalHeaderMatches(const byte* local, usize header_size, const Entry& item, u16 flags, std::string_view name) {
    return LoadLe<u32>(local) == kSigLocalHeader && LoadLe<u16>(local + kLocalFlagsOff) == flags &&
           LoadLe<u16>(local + kLocalMethodOff) == static_cast<u16>(item.method) &&
           LoadLe<u16>(local + kLocalNameLenOff) == name.size() &&
           std::string_view(reinterpret_cast<const char*>(local + header_size), name.size()) == name;
}

std::expected<void, VfsError> VerifyLocalSizes(const ByteSource& source, const byte* local, u64 extra_offset,
                                               u16 extra_length, const Entry& item, u16 flags,
                                               std::vector<byte>& scratch) {
    Entry recorded{0, LoadLe<u32>(local + kLocalCompSizeOff), LoadLe<u32>(local + kLocalSizeOff),
                   LoadLe<u32>(local + kLocalCrcOff)};
    if (!ExpandSizes({}, recorded, 0)) {
        scratch.resize(extra_length);
        if (!io::ReadExact(source, extra_offset, scratch)) return std::unexpected(VfsError::Io);
        if (!ExpandSizes(scratch, recorded, 0)) return kCorrupt;
    }
    const auto agrees = [streamed = (flags & kFlagDataDescriptor) != 0](u64 actual, u64 expected) {
        return actual == expected || (streamed && actual == 0);
    };
    if (!agrees(recorded.size, item.size) || !agrees(recorded.compressed_size, item.compressed_size) ||
        !agrees(recorded.crc, item.crc))
        return kCorrupt;
    return {};
}

// Resolve the data offset once. A streaming writer (bit 3) can leave sizes
// and CRC unset in the local header until it appends a data descriptor.
std::expected<u64, VfsError> DataOffset(const ByteSource& source, u64 boundary, const Entry& item, u16 flags,
                                        std::string_view name, std::vector<byte>& scratch) {
    constexpr usize kHeaderSize = 30;
    scratch.resize(kHeaderSize + name.size());
    if (!Fits(boundary, item.offset, scratch.size())) return kCorrupt;
    if (!io::ReadExact(source, item.offset, scratch)) return std::unexpected(VfsError::Io);
    const auto* local = scratch.data();
    if (!LocalHeaderMatches(local, kHeaderSize, item, flags, name)) return kCorrupt;
    const auto extra_length = LoadLe<u16>(local + 28);
    const auto extra_offset = item.offset + scratch.size();
    if (!Fits(boundary, extra_offset, extra_length)) return kCorrupt;
    const auto start = extra_offset + extra_length;
    if (!Fits(boundary, start, item.compressed_size)) return kCorrupt;
    if (const auto verified = VerifyLocalSizes(source, local, extra_offset, extra_length, item, flags, scratch);
        !verified)
        return std::unexpected(verified.error());
    return start;
}

bool IsUnixSymlink(const byte* file) noexcept {
    // Unix creators put the file mode in the high word of external attributes.
    // A link's payload is a path, never a readable package asset.
    constexpr auto kUnixCreator = byte{3};
    constexpr auto kMacosCreator = byte{19};
    const auto mode = LoadLe<u16>(file + 40);
    return (file[kExternalAttrCreatorByte] == kUnixCreator || file[kExternalAttrCreatorByte] == kMacosCreator) &&
           (mode & kUnixFileTypeMask) == kUnixSymlinkType;
}

bool ExceedsSizeLimits(const Entry& item, u64 remaining, const ZipLimits& limits) noexcept {
    return item.size > limits.max_file_size || item.size > remaining || item.size > std::vector<byte>{}.max_size() ||
           (item.size && (!item.compressed_size || (item.size - 1) / item.compressed_size >= limits.max_ratio));
}

struct CentralHeader {
    std::string_view name;
    std::span<const byte> extras;
    const byte* file = nullptr;
    u16 flags = 0;
    u16 method = 0;
    bool skip = false;
};

std::expected<CentralHeader, VfsError> ReadCentralHeader(core::ByteReader& records) {
    const auto header = records.Take(46);
    if (!header) return kCorrupt;
    const auto* file = header->data();
    if (LoadLe<u32>(file) != kSigCentralHeader) return kCorrupt;
    const auto flags = LoadLe<u16>(file + 8);
    const auto method = LoadLe<u16>(file + 10);
    if ((flags & kFlagEncrypted) != 0) return std::unexpected(VfsError::Denied);
    const bool supported_method = method == kMethodStored || method == kMethodDeflate
#if defined(ENGINE_ZIP_HAS_ZSTD)
                                  || method == kMethodZstd
#endif
        ;
    if (!supported_method) return kCorrupt;
    const auto filename = records.Take(LoadLe<u16>(file + 28));
    const auto extras = records.Take(LoadLe<u16>(file + 30));
    if (!filename || !extras || !records.Take(LoadLe<u16>(file + kCdCommentLenOff))) return kCorrupt;
    if (IsUnixSymlink(file)) return CentralHeader{{}, {}, nullptr, 0, 0, true};
    const std::string_view name{reinterpret_cast<const char*>(filename->data()), filename->size()};
    return CentralHeader{name, *extras, file, flags, method, false};
}

struct ParsedEntry {
    std::string_view name;
    Entry item{};
    bool skip = false;
};

std::expected<ParsedEntry, VfsError> ReadCentralEntry(const ByteSource& source, u64 boundary, core::ByteReader& records,
                                                      const ZipLimits& limits, u64& remaining,
                                                      std::vector<byte>& scratch) {
    const auto hdr = ReadCentralHeader(records);
    if (!hdr) return std::unexpected(hdr.error());
    if (hdr->skip) return ParsedEntry{{}, {}, true};

    Entry item{LoadLe<u32>(hdr->file + kCdLocalOff), LoadLe<u32>(hdr->file + kCdCompSizeOff),
               LoadLe<u32>(hdr->file + kCdSizeOff), LoadLe<u32>(hdr->file + kCdCrcOff),
               static_cast<CompressionMethod>(hdr->method)};
    if (!ExpandSizes(hdr->extras, item, LoadLe<u16>(hdr->file + kCdDiskStartOff))) return kCorrupt;
    if (hdr->name.ends_with('/')) {
        if (!io::NormalizeDirectory(hdr->name)) return std::unexpected(VfsError::InvalidPath);
        return item.size == 0 ? std::expected<ParsedEntry, VfsError>(ParsedEntry{{}, {}, true}) : kCorrupt;
    }
    if (hdr->name.empty() || hdr->name.size() > io::kMaxPathSize) return std::unexpected(VfsError::InvalidPath);
    if (item.method == CompressionMethod::Stored && item.compressed_size != item.size) return kCorrupt;
    if (ExceedsSizeLimits(item, remaining, limits)) return kTooLarge;
    remaining -= item.size;
    const auto offset = DataOffset(source, boundary, item, hdr->flags, hdr->name, scratch);
    if (!offset) return std::unexpected(offset.error());
    item.offset = *offset;
    return ParsedEntry{hdr->name, item, false};
}

} // namespace

std::expected<Directory, VfsError> ReadDirectory(const ByteSource& source, const ZipLimits& limits) {
    const auto location = LocateDirectory(source);
    if (!location) return std::unexpected(location.error());
    if (location->count > limits.max_entries || location->size > limits.max_directory_bytes) return kTooLarge;

    std::vector<byte> central(static_cast<usize>(location->size));
    if (!io::ReadExact(source, location->offset, central)) return std::unexpected(VfsError::Io);
    core::ByteReader records{std::span{central}};
    std::vector<byte> scratch;
    std::vector<std::string_view> names;
    std::vector<Entry> entries;
    const auto count = static_cast<usize>(location->count);
    names.reserve(count);
    entries.reserve(count);
    auto remaining = limits.max_total_size;
    for (usize i = 0; i < count; ++i) {
        const auto parsed = ReadCentralEntry(source, location->offset, records, limits, remaining, scratch);
        if (!parsed) return std::unexpected(parsed.error());
        if (parsed->skip) continue;
        entries.push_back(parsed->item);
        names.push_back(parsed->name);
    }
    if (records.Remaining() != 0) return kCorrupt;
    auto table = io::NameTable::Build(names);
    if (!table) return std::unexpected(table.error());
    return Directory{std::move(*table), std::move(entries)};
}

} // namespace io::zip
