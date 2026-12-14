#include "content/retail/emi.hpp"

#include "wire/wire.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <bitset>
#include <string_view>
#include <utility>

namespace content::retail {
namespace {

constexpr std::array<std::byte, 8> emi_magic = {
    std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
    std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}
};
constexpr std::byte canonical_header_fill{0x2e};
constexpr std::byte canonical_payload_fill{0x5f};
constexpr std::size_t max_emi_entries = (emi_sector_size - emi_header_size) / emi_toc_entry_size;

[[noreturn]] void invalid(std::string_view message) {
    throw std::runtime_error("invalid EMI archive: " + std::string(message));
}

void write_u16(std::vector<std::byte>& bytes, std::size_t offset, std::uint16_t value) {
    bytes[offset] = static_cast<std::byte>(value & 0xff);
    bytes[offset + 1] = static_cast<std::byte>(value >> 8);
}

void write_u32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned index = 0; index < 4; ++index) {
        bytes[offset + index] = static_cast<std::byte>((value >> (index * 8)) & 0xff);
    }
}

std::uint64_t align_sector(std::uint64_t value) {
    if (value > std::numeric_limits<std::uint64_t>::max() - (emi_sector_size - 1)) {
        invalid("sector alignment overflows");
    }
    return (value + emi_sector_size - 1) & ~(static_cast<std::uint64_t>(emi_sector_size) - 1);
}

std::size_t checked_size(std::uint64_t value) {
    if (value > std::numeric_limits<std::size_t>::max()) {
        invalid("archive exceeds addressable memory");
    }
    return static_cast<std::size_t>(value);
}

std::uint32_t first_word(std::span<const std::byte> payload) {
    std::uint32_t word = 0;
    for (std::size_t index = 0; index < std::min<std::size_t>(payload.size(), 4); ++index) {
        word |= std::to_integer<std::uint32_t>(payload[index]) << (index * 8);
    }
    return word;
}

std::vector<std::byte> resized_padding(const std::vector<std::byte>& original,
                                       std::size_t wanted, std::byte default_fill) {
    if (original.size() == wanted) return original;
    std::vector<std::byte> result(wanted, original.empty() ? default_fill : original.front());
    std::copy_n(original.begin(), std::min(original.size(), wanted), result.begin());
    return result;
}

void validate_index(const EmiArchive& archive, std::size_t index) {
    if (index >= archive.entries.size()) {
        throw std::out_of_range("EMI entry index " + std::to_string(index) + " is out of range");
    }
}

} // namespace

EmiArchive parse_emi(std::span<const std::byte> bytes) {
    if (bytes.size() < emi_header_size) invalid("file is shorter than the header");
    if (bytes.size() % emi_sector_size != 0) invalid("container size is not sector aligned");

    const auto count = wire::u32(bytes, 0);
    const auto table_end = static_cast<std::uint64_t>(emi_header_size) +
                           static_cast<std::uint64_t>(count) * emi_toc_entry_size;
    if (count == 0 || count > max_emi_entries || table_end > emi_sector_size) {
        invalid("entry table does not fit before data");
    }
    if (table_end > bytes.size()) invalid("entry table extends beyond end of file");
    if (!std::equal(emi_magic.begin(), emi_magic.end(), bytes.begin() + 8)) {
        invalid("bad magic");
    }

    EmiArchive archive;
    archive.version = wire::u32(bytes, 4);
    archive.magic = emi_magic;
    archive.header_padding.assign(bytes.begin() + static_cast<std::ptrdiff_t>(table_end),
                                  bytes.begin() + emi_sector_size);
    archive.entries.reserve(count);

    std::uint64_t offset = emi_sector_size;
    for (std::size_t index = 0; index < count; ++index) {
        const auto table_at = emi_header_size + index * emi_toc_entry_size;
        EmiEntry entry;
        entry.offset = offset;
        entry.size = wire::u32(bytes, table_at);
        entry.ram_ptr = wire::u32(bytes, table_at + 4);
        entry.first_word = wire::u32(bytes, table_at + 8);
        entry.file_type = wire::u16(bytes, table_at + 12);
        entry.table_unknown = wire::u16(bytes, table_at + 14);

        const auto end = offset + entry.size;
        if (end < offset || end > bytes.size()) invalid("entry extends beyond end of file");
        const auto aligned_end = align_sector(end);
        if (aligned_end > bytes.size()) invalid("entry padding extends beyond end of file");
        const auto payload_start = checked_size(offset);
        const auto payload_end = checked_size(end);
        const auto padding_end = checked_size(aligned_end);
        entry.payload.assign(bytes.begin() + static_cast<std::ptrdiff_t>(payload_start),
                             bytes.begin() + static_cast<std::ptrdiff_t>(payload_end));
        entry.padding.assign(bytes.begin() + static_cast<std::ptrdiff_t>(payload_end),
                             bytes.begin() + static_cast<std::ptrdiff_t>(padding_end));
        archive.entries.push_back(std::move(entry));
        offset = aligned_end;
    }
    archive.trailing_padding.assign(bytes.begin() + static_cast<std::ptrdiff_t>(checked_size(offset)),
                                    bytes.end());
    return archive;
}

std::vector<std::byte> encode_emi(const EmiArchive& archive) {
    const auto count = archive.entries.size();
    if (count == 0 || count > max_emi_entries) invalid("entry count must be 1 through 127");
    if (archive.magic != emi_magic) invalid("bad magic");
    const auto table_end = emi_header_size + count * emi_toc_entry_size;

    std::vector<std::byte> bytes(emi_sector_size, std::byte{0});
    write_u32(bytes, 0, static_cast<std::uint32_t>(count));
    write_u32(bytes, 4, archive.version);
    std::copy(archive.magic.begin(), archive.magic.end(), bytes.begin() + 8);

    const auto header_pad = resized_padding(archive.header_padding, emi_sector_size - table_end,
                                            canonical_header_fill);
    std::copy(header_pad.begin(), header_pad.end(),
              bytes.begin() + static_cast<std::ptrdiff_t>(table_end));

    std::uint64_t offset = emi_sector_size;
    for (std::size_t index = 0; index < count; ++index) {
        const auto& entry = archive.entries[index];
        if (entry.payload.size() > std::numeric_limits<std::uint32_t>::max()) {
            invalid("entry exceeds 4 GiB");
        }
        const auto table_at = emi_header_size + index * emi_toc_entry_size;
        write_u32(bytes, table_at, static_cast<std::uint32_t>(entry.payload.size()));
        write_u32(bytes, table_at + 4, entry.ram_ptr);
        write_u32(bytes, table_at + 8, entry.first_word);
        write_u16(bytes, table_at + 12, entry.file_type);
        write_u16(bytes, table_at + 14, entry.table_unknown);

        const auto payload_start = checked_size(offset);
        if (payload_start > bytes.max_size() - entry.payload.size()) invalid("archive size overflows");
        bytes.resize(payload_start + entry.payload.size());
        std::copy(entry.payload.begin(), entry.payload.end(),
                  bytes.begin() + static_cast<std::ptrdiff_t>(payload_start));
        const auto end = offset + entry.payload.size();
        if (end < offset) invalid("entry range overflows");
        const auto aligned_end = align_sector(end);
        const auto padding_size = checked_size(aligned_end - end);
        const auto padding = resized_padding(entry.padding, padding_size, canonical_payload_fill);
        bytes.insert(bytes.end(), padding.begin(), padding.end());
        offset = aligned_end;
    }
    if (archive.trailing_padding.size() > bytes.max_size() - bytes.size()) {
        invalid("archive size overflows");
    }
    bytes.insert(bytes.end(), archive.trailing_padding.begin(), archive.trailing_padding.end());
    if (bytes.size() % emi_sector_size != 0) {
        invalid("encoded container size is not sector aligned");
    }
    return bytes;
}

void replace_emi_payload(EmiArchive& archive, std::size_t index,
                         std::span<const std::byte> payload) {
    validate_index(archive, index);
    if (payload.size() > std::numeric_limits<std::uint32_t>::max()) invalid("entry exceeds 4 GiB");
    auto& entry = archive.entries[index];
    entry.payload = std::vector<std::byte>(payload.begin(), payload.end());
    entry.size = static_cast<std::uint32_t>(entry.payload.size());
    entry.first_word = first_word(entry.payload);
}

void relocate_emi_entry(EmiArchive& archive, std::size_t index, std::uint32_t ram_ptr) {
    validate_index(archive, index);
    archive.entries[index].ram_ptr = ram_ptr;
}

std::vector<std::byte> rebuild_emi(std::span<const std::byte> original,
                                   std::span<const EmiReplacement> replacements,
                                   std::span<const EmiRelocation> relocations) {
    auto archive = parse_emi(original);
    std::bitset<max_emi_entries> changed;
    for (const auto& replacement : replacements) {
        validate_index(archive, replacement.index);
        if (changed.test(replacement.index)) invalid("entry has multiple replacements");
        changed.set(replacement.index);
        replace_emi_payload(archive, replacement.index, replacement.payload);
    }
    changed.reset();
    for (const auto& relocation : relocations) {
        validate_index(archive, relocation.index);
        if (changed.test(relocation.index)) invalid("entry has multiple relocations");
        changed.set(relocation.index);
        relocate_emi_entry(archive, relocation.index, relocation.ram_ptr);
    }
    return encode_emi(archive);
}

} // namespace content::retail
