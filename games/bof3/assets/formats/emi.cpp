#include <bof3/assets/formats/emi.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>
#include <bitset>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace bof3::assets::formats {
namespace {

constexpr std::array<std::byte, kEmiMagicSize> kEmiMagic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'},
                                                            std::byte{'H'}, std::byte{'_'}, std::byte{'T'},
                                                            std::byte{'B'}, std::byte{'L'}};
constexpr std::byte kCanonicalHeaderFill{0x2e};
constexpr std::byte kCanonicalPayloadFill{0x5f};
constexpr usize kMaxEmiEntries = (kEmiSectorSize - kEmiHeaderSize) / kEmiTocEntrySize;
constexpr u32 kByteMask = 0xffu;
constexpr usize kWordBytes = 4u;
constexpr usize kEmiVersionOffset = 4u;
constexpr usize kEmiMagicOffset = 8u;
constexpr usize kTocRamPtrOffset = 4u;
constexpr usize kTocFirstWordOffset = 8u;
constexpr usize kTocFileTypeOffset = 12u;
constexpr usize kTocUnknownOffset = 14u;

[[noreturn]] void Invalid(std::string_view message) {
    throw std::runtime_error("invalid EMI archive: " + std::string(message));
}

void WriteU16(std::vector<std::byte>& bytes, usize offset, u16 value) {
    bytes[offset] = static_cast<std::byte>(value & kByteMask);
    bytes[offset + 1] = static_cast<std::byte>(value >> wire::kBitsPerByte);
}

void WriteU32(std::vector<std::byte>& bytes, usize offset, u32 value) {
    for (u32 index = 0; index < kWordBytes; ++index) {
        bytes[offset + index] = static_cast<std::byte>((value >> (index * wire::kBitsPerByte)) & kByteMask);
    }
}

u64 AlignSector(u64 value) {
    if (value > std::numeric_limits<u64>::max() - (kEmiSectorSize - 1)) {
        Invalid("sector alignment overflows");
    }
    return (value + kEmiSectorSize - 1) & ~(static_cast<u64>(kEmiSectorSize) - 1);
}

usize CheckedSize(u64 value) {
    if (value > std::numeric_limits<usize>::max()) {
        Invalid("archive exceeds addressable memory");
    }
    return static_cast<usize>(value);
}

u32 FirstWord(std::span<const std::byte> payload) {
    u32 word = 0;
    for (usize index = 0; index < std::min<usize>(payload.size(), kWordBytes); ++index) {
        word |= std::to_integer<u32>(payload[index]) << (index * wire::kBitsPerByte);
    }
    return word;
}

std::vector<std::byte> ResizedPadding(const std::vector<std::byte>& original, usize wanted, std::byte default_fill) {
    if (original.size() == wanted) return original;
    std::vector<std::byte> result(wanted, original.empty() ? default_fill : original.front());
    std::copy_n(original.begin(), std::min(original.size(), wanted), result.begin());
    return result;
}

void ValidateIndex(const EmiArchive& archive, usize index) {
    if (index >= archive.entries.size()) {
        throw std::out_of_range("EMI entry index " + std::to_string(index) + " is out of range");
    }
}

} // namespace

EmiArchive ParseEmiToc(std::span<const std::byte> header_sector, u64 file_size) {
    if (file_size < kEmiHeaderSize) Invalid("file is shorter than the header");
    if (file_size % kEmiSectorSize != 0) Invalid("container size is not sector aligned");
    if (header_sector.size() < kEmiSectorSize) Invalid("file is shorter than the header");

    const auto count = wire::Read32(header_sector, 0);
    const auto table_end = static_cast<u64>(kEmiHeaderSize) + static_cast<u64>(count) * kEmiTocEntrySize;
    if (count == 0 || count > kMaxEmiEntries || table_end > kEmiSectorSize) {
        Invalid("entry table does not fit before data");
    }
    if (table_end > file_size) Invalid("entry table extends beyond end of file");
    if (!std::equal(kEmiMagic.begin(), kEmiMagic.end(), header_sector.begin() + kEmiMagicOffset)) {
        Invalid("bad magic");
    }

    EmiArchive archive;
    archive.version = wire::Read32(header_sector, kEmiVersionOffset);
    archive.magic = kEmiMagic;
    archive.entries.reserve(count);

    u64 offset = kEmiSectorSize;
    for (usize index = 0; index < count; ++index) {
        const auto table_at = kEmiHeaderSize + index * kEmiTocEntrySize;
        EmiEntry entry;
        entry.offset = offset;
        entry.size = wire::Read32(header_sector, table_at);
        entry.ram_ptr = wire::Read32(header_sector, table_at + kTocRamPtrOffset);
        entry.first_word = wire::Read32(header_sector, table_at + kTocFirstWordOffset);
        entry.file_type = wire::Read16(header_sector, table_at + kTocFileTypeOffset);
        entry.table_unknown = wire::Read16(header_sector, table_at + kTocUnknownOffset);

        const auto end = offset + entry.size;
        if (end < offset || end > file_size) Invalid("entry extends beyond end of file");
        const auto aligned_end = AlignSector(end);
        if (aligned_end > file_size) Invalid("entry padding extends beyond end of file");
        archive.entries.push_back(std::move(entry));
        offset = aligned_end;
    }
    return archive;
}

std::optional<std::span<const std::byte>> SliceEmiEntry(std::span<const std::byte> archive, u32 ram_ptr,
                                                        u16 file_type) {
    if (archive.size() < kEmiSectorSize) return std::nullopt;
    const auto toc = ParseEmiToc(archive.first(kEmiSectorSize), archive.size());
    for (const auto& entry : toc.entries) {
        if (entry.file_type == file_type && entry.ram_ptr == ram_ptr) {
            return archive.subspan(static_cast<usize>(entry.offset), entry.size);
        }
    }
    return std::nullopt;
}

std::span<const std::byte> FindEntry(const EmiArchive& archive, u32 address, u16 type) noexcept {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    return {};
}

std::span<const std::byte> Entry(const EmiArchive& archive, u32 address, u16 type) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    throw std::runtime_error("missing catalog archive entry");
}

EmiArchive ParseEmi(std::span<const std::byte> bytes) {
    EmiArchive archive = ParseEmiToc(bytes, bytes.size());
    const auto table_end =
        static_cast<u64>(kEmiHeaderSize) + static_cast<u64>(archive.entries.size()) * kEmiTocEntrySize;
    archive.header_padding.assign(bytes.begin() + static_cast<isize>(table_end), bytes.begin() + kEmiSectorSize);
    u64 offset = kEmiSectorSize;
    for (auto& entry : archive.entries) {
        const auto end = entry.offset + entry.size;
        const auto aligned_end = AlignSector(end);
        const auto payload_start = CheckedSize(entry.offset);
        const auto payload_end = CheckedSize(end);
        const auto padding_end = CheckedSize(aligned_end);
        entry.payload.assign(bytes.begin() + static_cast<isize>(payload_start),
                             bytes.begin() + static_cast<isize>(payload_end));
        entry.padding.assign(bytes.begin() + static_cast<isize>(payload_end),
                             bytes.begin() + static_cast<isize>(padding_end));
        offset = aligned_end;
    }
    archive.trailing_padding.assign(bytes.begin() + static_cast<isize>(CheckedSize(offset)), bytes.end());
    return archive;
}

std::vector<std::byte> EncodeEmi(const EmiArchive& archive) {
    const auto count = archive.entries.size();
    if (count == 0 || count > kMaxEmiEntries) Invalid("entry count must be 1 through 127");
    if (archive.magic != kEmiMagic) Invalid("bad magic");
    const auto table_end = kEmiHeaderSize + count * kEmiTocEntrySize;

    std::vector<std::byte> bytes(kEmiSectorSize, std::byte{0});
    WriteU32(bytes, 0, static_cast<u32>(count));
    WriteU32(bytes, kEmiVersionOffset, archive.version);
    std::ranges::copy(archive.magic, bytes.begin() + kEmiMagicOffset);

    const auto header_pad = ResizedPadding(archive.header_padding, kEmiSectorSize - table_end, kCanonicalHeaderFill);
    std::ranges::copy(header_pad, bytes.begin() + static_cast<isize>(table_end));

    u64 offset = kEmiSectorSize;
    for (usize index = 0; index < count; ++index) {
        const auto& entry = archive.entries[index];
        if (entry.payload.size() > std::numeric_limits<u32>::max()) {
            Invalid("entry exceeds 4 GiB");
        }
        const auto table_at = kEmiHeaderSize + index * kEmiTocEntrySize;
        WriteU32(bytes, table_at, static_cast<u32>(entry.payload.size()));
        WriteU32(bytes, table_at + kTocRamPtrOffset, entry.ram_ptr);
        WriteU32(bytes, table_at + kTocFirstWordOffset, entry.first_word);
        WriteU16(bytes, table_at + kTocFileTypeOffset, entry.file_type);
        WriteU16(bytes, table_at + kTocUnknownOffset, entry.table_unknown);

        const auto payload_start = CheckedSize(offset);
        if (payload_start > bytes.max_size() - entry.payload.size()) Invalid("archive size overflows");
        bytes.resize(payload_start + entry.payload.size());
        std::ranges::copy(entry.payload, bytes.begin() + static_cast<isize>(payload_start));
        const auto end = offset + entry.payload.size();
        if (end < offset) Invalid("entry range overflows");
        const auto aligned_end = AlignSector(end);
        const auto padding_size = CheckedSize(aligned_end - end);
        const auto padding = ResizedPadding(entry.padding, padding_size, kCanonicalPayloadFill);
        bytes.insert(bytes.end(), padding.begin(), padding.end());
        offset = aligned_end;
    }
    if (archive.trailing_padding.size() > bytes.max_size() - bytes.size()) {
        Invalid("archive size overflows");
    }
    bytes.insert(bytes.end(), archive.trailing_padding.begin(), archive.trailing_padding.end());
    if (bytes.size() % kEmiSectorSize != 0) {
        Invalid("encoded container size is not sector aligned");
    }
    return bytes;
}

void ReplaceEmiPayload(EmiArchive& archive, usize index, std::span<const std::byte> payload) {
    ValidateIndex(archive, index);
    if (payload.size() > std::numeric_limits<u32>::max()) Invalid("entry exceeds 4 GiB");
    auto& entry = archive.entries[index];
    entry.payload = std::vector<std::byte>(payload.begin(), payload.end());
    entry.size = static_cast<u32>(entry.payload.size());
    entry.first_word = FirstWord(entry.payload);
}

void RelocateEmiEntry(EmiArchive& archive, usize index, u32 ram_ptr) {
    ValidateIndex(archive, index);
    archive.entries[index].ram_ptr = ram_ptr;
}

std::vector<std::byte> RebuildEmi(std::span<const std::byte> original, std::span<const EmiReplacement> replacements,
                                  std::span<const EmiRelocation> relocations) {
    auto archive = ParseEmi(original);
    std::bitset<kMaxEmiEntries> changed;
    for (const auto& replacement : replacements) {
        ValidateIndex(archive, replacement.index);
        if (changed.test(replacement.index)) Invalid("entry has multiple replacements");
        changed.set(replacement.index);
        ReplaceEmiPayload(archive, replacement.index, replacement.payload);
    }
    changed.reset();
    for (const auto& relocation : relocations) {
        ValidateIndex(archive, relocation.index);
        if (changed.test(relocation.index)) Invalid("entry has multiple relocations");
        changed.set(relocation.index);
        RelocateEmiEntry(archive, relocation.index, relocation.ram_ptr);
    }
    return EncodeEmi(archive);
}

} // namespace bof3::assets::formats
