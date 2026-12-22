#include "zip_directory.hpp"

#include <foundation/base/bytes.hpp>
#include <foundation/base/types.hpp>
#include <foundation/io/path.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>

namespace foundation::archive::zip {
namespace {

using namespace foundation::types;
using base::load_le;
using io::byte_source;
using io::vfs_error;

constexpr auto corrupt = std::unexpected(vfs_error::corrupt);
constexpr auto too_large = std::unexpected(vfs_error::too_large);

struct directory_location {
    u64 offset;
    u64 size;
    u64 count;
};

constexpr bool fits(u64 end, u64 offset, u64 size) noexcept {
    return offset <= end && size <= end - offset;
}

template <usize N> std::expected<std::array<byte, N>, vfs_error> read_record(const byte_source& source, u64 offset) {
    std::array<byte, N> data;
    if (!fits(source.size(), offset, N)) return corrupt;
    if (!io::read_exact(source, offset, data)) return std::unexpected(vfs_error::io);
    return data;
}

std::expected<directory_location, vfs_error> read_zip64_directory(const byte_source& source, const byte* locator,
                                                                   u64& boundary) {
    if (load_le<u32>(locator + 4) != 0 || load_le<u32>(locator + 16) != 1) return corrupt;
    const auto offset = load_le<u64>(locator + 8);
    const auto extended = read_record<56>(source, offset);
    if (!extended) return std::unexpected(extended.error());
    const auto* data = extended->data();
    if (load_le<u32>(data) != 0x06064b50u || !fits(boundary, offset, extended->size()) ||
        load_le<u64>(data + 4) != boundary - offset - 12 || load_le<u64>(data + 16) != 0 ||
        load_le<u64>(data + 24) != load_le<u64>(data + 32))
        return corrupt;
    boundary = offset;
    return directory_location{load_le<u64>(data + 48), load_le<u64>(data + 40), load_le<u64>(data + 32)};
}

// PKWARE APPNOTE 4.3.14-16. The locator immediately precedes the ordinary
// trailer. A classic archive with exactly 65,535 entries can lack a locator.
std::expected<directory_location, vfs_error> locate_directory(const byte_source& source) {
    constexpr usize trailer_size = 22;
    constexpr usize locator_size = 20;
    constexpr usize max_tail = trailer_size + locator_size + 65535;
    if (source.size() < trailer_size) return corrupt;
    const auto tail_size = static_cast<usize>(std::min<u64>(source.size(), max_tail));
    const u64 first = source.size() - tail_size;
    std::vector<byte> tail(tail_size);
    if (!io::read_exact(source, first, tail)) return std::unexpected(vfs_error::io);

    for (usize pos = tail.size() - trailer_size + 1; pos-- > 0;) {
        const auto* end = tail.data() + pos;
        if (load_le<u32>(end) != 0x06054b50u || pos + trailer_size + load_le<u16>(end + 20) != tail.size()) continue;
        if (load_le<u32>(end + 4) != 0 || load_le<u16>(end + 8) != load_le<u16>(end + 10)) return corrupt;
        auto boundary = first + pos;
        directory_location result{load_le<u32>(end + 16), load_le<u32>(end + 12), load_le<u16>(end + 10)};
        if (pos >= locator_size && load_le<u32>(end - locator_size) == 0x07064b50u) {
            boundary -= locator_size;
            const auto zip64 = read_zip64_directory(source, end - locator_size, boundary);
            if (!zip64) return std::unexpected(zip64.error());
            result = *zip64;
        }
        if (!fits(boundary, result.offset, result.size) || result.count > result.size / 46u) return corrupt;
        return result;
    }
    return corrupt;
}

// APPNOTE 4.5.3. Only sentinel fields consume values from the ZIP64 record,
// in fixed order. Disk zero is the sole supported volume.
bool expand_sizes(std::span<const byte> extras, entry& item, u16 disk) {
    constexpr auto marker = std::numeric_limits<u32>::max();
    if (item.size != marker && item.compressed_size != marker && item.offset != marker && disk == 0) return true;
    base::byte_reader fields(extras);
    while (fields.remaining() > 0) {
        const auto tag = fields.le<u16>();
        const auto length = fields.le<u16>();
        if (!tag || !length) return false;
        const auto payload = fields.take(*length);
        if (!payload) return false;
        if (*tag != 1) continue;
        base::byte_reader sizes(*payload);
        for (auto* value : {&item.size, &item.compressed_size, &item.offset}) {
            if (*value != marker) continue;
            const auto wide = sizes.le<u64>();
            if (!wide) return false;
            *value = *wide;
        }
        return disk == 0 || (disk == 0xffffu && sizes.le<u32>() == 0u);
    }
    return false;
}

bool local_header_matches(const byte* local, usize header_size, const entry& item, u16 flags,
                          std::string_view name) {
    return load_le<u32>(local) == 0x04034b50u && load_le<u16>(local + 6) == flags &&
           load_le<u16>(local + 8) == (item.deflated ? 8 : 0) && load_le<u16>(local + 26) == name.size() &&
           std::string_view(reinterpret_cast<const char*>(local + header_size), name.size()) == name;
}

std::expected<void, vfs_error> verify_local_sizes(const byte_source& source, const byte* local, u64 extra_offset,
                                                  u16 extra_length, const entry& item, u16 flags,
                                                  std::vector<byte>& scratch) {
    entry recorded{0, load_le<u32>(local + 18), load_le<u32>(local + 22), load_le<u32>(local + 14)};
    if (!expand_sizes({}, recorded, 0)) {
        scratch.resize(extra_length);
        if (!io::read_exact(source, extra_offset, scratch)) return std::unexpected(vfs_error::io);
        if (!expand_sizes(scratch, recorded, 0)) return corrupt;
    }
    const auto agrees = [streamed = (flags & 8u) != 0](u64 actual, u64 expected) {
        return actual == expected || (streamed && actual == 0);
    };
    if (!agrees(recorded.size, item.size) || !agrees(recorded.compressed_size, item.compressed_size) ||
        !agrees(recorded.crc, item.crc))
        return corrupt;
    return {};
}

// Resolve the data offset once. A streaming writer (bit 3) can leave sizes
// and CRC unset in the local header until it appends a data descriptor.
std::expected<u64, vfs_error> data_offset(const byte_source& source, u64 boundary, const entry& item, u16 flags,
                                          std::string_view name, std::vector<byte>& scratch) {
    constexpr usize header_size = 30;
    scratch.resize(header_size + name.size());
    if (!fits(boundary, item.offset, scratch.size())) return corrupt;
    if (!io::read_exact(source, item.offset, scratch)) return std::unexpected(vfs_error::io);
    const auto* local = scratch.data();
    if (!local_header_matches(local, header_size, item, flags, name)) return corrupt;
    const auto extra_length = load_le<u16>(local + 28);
    const auto extra_offset = item.offset + scratch.size();
    if (!fits(boundary, extra_offset, extra_length)) return corrupt;
    const auto start = extra_offset + extra_length;
    if (!fits(boundary, start, item.compressed_size)) return corrupt;
    if (const auto verified = verify_local_sizes(source, local, extra_offset, extra_length, item, flags, scratch);
        !verified)
        return std::unexpected(verified.error());
    return start;
}

bool is_unix_symlink(const byte* file) noexcept {
    // Unix creators put the file mode in the high word of external attributes.
    // A link's payload is a path, never a readable package asset.
    constexpr auto unix_creator = byte{3};
    constexpr auto macos_creator = byte{19};
    const auto mode = load_le<u16>(file + 40);
    return (file[5] == unix_creator || file[5] == macos_creator) && (mode & 0170000u) == 0120000u;
}

bool exceeds_size_limits(const entry& item, u64 remaining, const zip_limits& limits) noexcept {
    return item.size > limits.max_file_size || item.size > remaining || item.size > std::vector<byte>{}.max_size() ||
           (item.size && (!item.compressed_size || (item.size - 1) / item.compressed_size >= limits.max_ratio));
}

struct central_header {
    std::string_view name;
    std::span<const byte> extras;
    const byte* file = nullptr;
    u16 flags = 0;
    u16 method = 0;
    bool skip = false;
};

std::expected<central_header, vfs_error> read_central_header(base::byte_reader& records) {
    const auto header = records.take(46);
    if (!header) return corrupt;
    const auto* file = header->data();
    if (load_le<u32>(file) != 0x02014b50u) return corrupt;
    const auto flags = load_le<u16>(file + 8);
    const auto method = load_le<u16>(file + 10);
    if ((flags & 1u) != 0) return std::unexpected(vfs_error::denied);
    if (method != 0 && method != 8) return corrupt;
    const auto filename = records.take(load_le<u16>(file + 28));
    const auto extras = records.take(load_le<u16>(file + 30));
    if (!filename || !extras || !records.take(load_le<u16>(file + 32))) return corrupt;
    if (is_unix_symlink(file)) return central_header{{}, {}, nullptr, 0, 0, true};
    const std::string_view name{reinterpret_cast<const char*>(filename->data()), filename->size()};
    return central_header{name, *extras, file, flags, method, false};
}

struct parsed_entry {
    std::string_view name;
    entry item{};
    bool skip = false;
};

std::expected<parsed_entry, vfs_error> read_central_entry(const byte_source& source, u64 boundary,
                                                          base::byte_reader& records, const zip_limits& limits,
                                                          u64& remaining, std::vector<byte>& scratch) {
    const auto hdr = read_central_header(records);
    if (!hdr) return std::unexpected(hdr.error());
    if (hdr->skip) return parsed_entry{{}, {}, true};

    entry item{load_le<u32>(hdr->file + 42), load_le<u32>(hdr->file + 20), load_le<u32>(hdr->file + 24),
               load_le<u32>(hdr->file + 16), hdr->method == 8};
    if (!expand_sizes(hdr->extras, item, load_le<u16>(hdr->file + 34))) return corrupt;
    if (hdr->name.ends_with('/')) {
        if (!io::normalize_directory(hdr->name)) return std::unexpected(vfs_error::invalid_path);
        return item.size == 0 ? std::expected<parsed_entry, vfs_error>(parsed_entry{{}, {}, true}) : corrupt;
    }
    if (hdr->name.empty() || hdr->name.size() > io::max_path_size) return std::unexpected(vfs_error::invalid_path);
    if (!item.deflated && item.compressed_size != item.size) return corrupt;
    if (exceeds_size_limits(item, remaining, limits)) return too_large;
    remaining -= item.size;
    const auto offset = data_offset(source, boundary, item, hdr->flags, hdr->name, scratch);
    if (!offset) return std::unexpected(offset.error());
    item.offset = *offset;
    return parsed_entry{hdr->name, item, false};
}

} // namespace

std::expected<directory, vfs_error> read_directory(const byte_source& source, const zip_limits& limits) {
    const auto location = locate_directory(source);
    if (!location) return std::unexpected(location.error());
    if (location->count > limits.max_entries || location->size > limits.max_directory_bytes) return too_large;

    std::vector<byte> central(static_cast<usize>(location->size));
    if (!io::read_exact(source, location->offset, central)) return std::unexpected(vfs_error::io);
    base::byte_reader records{std::span{central}};
    std::vector<byte> scratch;
    std::vector<std::string_view> names;
    std::vector<entry> entries;
    const auto count = static_cast<usize>(location->count);
    names.reserve(count);
    entries.reserve(count);
    auto remaining = limits.max_total_size;
    for (usize i = 0; i < count; ++i) {
        const auto parsed = read_central_entry(source, location->offset, records, limits, remaining, scratch);
        if (!parsed) return std::unexpected(parsed.error());
        if (parsed->skip) continue;
        entries.push_back(parsed->item);
        names.push_back(parsed->name);
    }
    if (records.remaining() != 0) return corrupt;
    auto table = io::name_table::build(names);
    if (!table) return std::unexpected(table.error());
    return directory{std::move(*table), std::move(entries)};
}

} // namespace foundation::archive::zip
