#include "zip_directory.hpp"

#include <engine/base/bytes.hpp>
#include <engine/base/io/path.hpp>
#include <engine/base/types.hpp>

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
    if (LoadLe<u32>(locator + 4) != 0 || LoadLe<u32>(locator + 16) != 1) return kCorrupt;
    const auto offset = LoadLe<u64>(locator + 8);
    const auto extended = ReadRecord<56>(source, offset);
    if (!extended) return std::unexpected(extended.error());
    const auto* data = extended->data();
    if (LoadLe<u32>(data) != 0x06064b50u || !Fits(boundary, offset, extended->size()) ||
        LoadLe<u64>(data + 4) != boundary - offset - 12 || LoadLe<u64>(data + 16) != 0 ||
        LoadLe<u64>(data + 24) != LoadLe<u64>(data + 32))
        return kCorrupt;
    boundary = offset;
    return DirectoryLocation{LoadLe<u64>(data + 48), LoadLe<u64>(data + 40), LoadLe<u64>(data + 32)};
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
        if (LoadLe<u32>(end) != 0x06054b50u || pos + kTrailerSize + LoadLe<u16>(end + 20) != tail.size()) continue;
        if (LoadLe<u32>(end + 4) != 0 || LoadLe<u16>(end + 8) != LoadLe<u16>(end + 10)) return kCorrupt;
        auto boundary = first + pos;
        DirectoryLocation result{LoadLe<u32>(end + 16), LoadLe<u32>(end + 12), LoadLe<u16>(end + 10)};
        if (pos >= kLocatorSize && LoadLe<u32>(end - kLocatorSize) == 0x07064b50u) {
            boundary -= kLocatorSize;
            const auto zip64 = ReadZip64Directory(source, end - kLocatorSize, boundary);
            if (!zip64) return std::unexpected(zip64.error());
            result = *zip64;
        }
        if (!Fits(boundary, result.offset, result.size) || result.count > result.size / 46u) return kCorrupt;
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
        return disk == 0 || (disk == 0xffffu && sizes.Le<u32>() == 0u);
    }
    return false;
}

bool LocalHeaderMatches(const byte* local, usize header_size, const Entry& item, u16 flags, std::string_view name) {
    return LoadLe<u32>(local) == 0x04034b50u && LoadLe<u16>(local + 6) == flags &&
           LoadLe<u16>(local + 8) == (item.deflated ? 8 : 0) && LoadLe<u16>(local + 26) == name.size() &&
           std::string_view(reinterpret_cast<const char*>(local + header_size), name.size()) == name;
}

std::expected<void, VfsError> VerifyLocalSizes(const ByteSource& source, const byte* local, u64 extra_offset,
                                               u16 extra_length, const Entry& item, u16 flags,
                                               std::vector<byte>& scratch) {
    Entry recorded{0, LoadLe<u32>(local + 18), LoadLe<u32>(local + 22), LoadLe<u32>(local + 14)};
    if (!ExpandSizes({}, recorded, 0)) {
        scratch.resize(extra_length);
        if (!io::ReadExact(source, extra_offset, scratch)) return std::unexpected(VfsError::Io);
        if (!ExpandSizes(scratch, recorded, 0)) return kCorrupt;
    }
    const auto agrees = [streamed = (flags & 8u) != 0](u64 actual, u64 expected) {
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
    return (file[5] == kUnixCreator || file[5] == kMacosCreator) && (mode & 0170000u) == 0120000u;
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
    if (LoadLe<u32>(file) != 0x02014b50u) return kCorrupt;
    const auto flags = LoadLe<u16>(file + 8);
    const auto method = LoadLe<u16>(file + 10);
    if ((flags & 1u) != 0) return std::unexpected(VfsError::Denied);
    if (method != 0 && method != 8) return kCorrupt;
    const auto filename = records.Take(LoadLe<u16>(file + 28));
    const auto extras = records.Take(LoadLe<u16>(file + 30));
    if (!filename || !extras || !records.Take(LoadLe<u16>(file + 32))) return kCorrupt;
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

    Entry item{LoadLe<u32>(hdr->file + 42), LoadLe<u32>(hdr->file + 20), LoadLe<u32>(hdr->file + 24),
               LoadLe<u32>(hdr->file + 16), hdr->method == 8};
    if (!ExpandSizes(hdr->extras, item, LoadLe<u16>(hdr->file + 34))) return kCorrupt;
    if (hdr->name.ends_with('/')) {
        if (!io::NormalizeDirectory(hdr->name)) return std::unexpected(VfsError::InvalidPath);
        return item.size == 0 ? std::expected<ParsedEntry, VfsError>(ParsedEntry{{}, {}, true}) : kCorrupt;
    }
    if (hdr->name.empty() || hdr->name.size() > io::kMaxPathSize) return std::unexpected(VfsError::InvalidPath);
    if (!item.deflated && item.compressed_size != item.size) return kCorrupt;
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
