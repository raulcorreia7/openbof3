#include <bof3/assets/formats/emi.hpp>
#include <engine/core/scalars.hpp>

#include "trial.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace {
using core::u16;
using core::u32;
using core::usize;
using namespace bof3::assets::formats;
std::vector<std::byte> RandomBytes(properties::Random& random, usize size) {
    std::vector<std::byte> bytes(size);
    for (auto& value : bytes) value = static_cast<std::byte>(random.NextU32() & 0xffu);
    return bytes;
}
usize Aligned(usize size) {
    return (size + kEmiSectorSize - 1) / kEmiSectorSize * kEmiSectorSize;
}
u32 FirstWord(std::span<const std::byte> payload) {
    u32 word = 0;
    for (usize i = 0; i < std::min(payload.size(), usize{4}); ++i) word |= std::to_integer<u32>(payload[i]) << (i * 8);
    return word;
}
usize PayloadSize(properties::Random& random) {
    const auto mode = random.Range(0, 4);
    if (mode == 0) return 0;
    if (mode == 1) return static_cast<usize>(random.Range(1, 64));
    if (mode == 2) return kEmiSectorSize - 1;
    const auto sectors = mode == 3 ? usize{1} : usize{2};
    return sectors * kEmiSectorSize + static_cast<usize>(random.Range(0, sectors * 80));
}
bool SameEntry(const EmiEntry& a, const EmiEntry& b) {
    return a.payload == b.payload && a.padding == b.padding && a.size == b.size && a.first_word == b.first_word &&
           a.ram_ptr == b.ram_ptr && a.file_type == b.file_type && a.table_unknown == b.table_unknown;
}
bool MatchesLayout(const EmiEntry& entry, const EmiEntry& source, std::span<const std::byte> payload, usize offset) {
    return entry.offset == offset && std::ranges::equal(entry.payload, payload) && entry.size == payload.size() &&
           entry.first_word == FirstWord(payload) && entry.ram_ptr == source.ram_ptr &&
           entry.file_type == source.file_type && entry.table_unknown == source.table_unknown &&
           entry.padding.size() == Aligned(payload.size()) - payload.size();
}
bool SameHeaders(const EmiArchive& a, const EmiArchive& b) {
    return a.version == b.version && a.magic == b.magic && a.header_padding == b.header_padding &&
           a.trailing_padding == b.trailing_padding;
}
EmiArchive MakeRandomEmi(properties::Random& random) {
    const auto count = static_cast<usize>(random.Range(1, 6));
    EmiArchive archive;
    archive.version = random.NextU32();
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding = RandomBytes(random, kEmiSectorSize - kEmiHeaderSize - count * kEmiTocEntrySize);
    archive.trailing_padding = RandomBytes(random, kEmiSectorSize * static_cast<usize>(random.Range(0, 2)));
    archive.entries.reserve(count);
    for (usize i = 0; i < count; ++i) {
        EmiEntry entry;
        entry.payload = RandomBytes(random, PayloadSize(random));
        entry.padding = RandomBytes(random, Aligned(entry.payload.size()) - entry.payload.size());
        entry.size = static_cast<u32>(entry.payload.size());
        entry.ram_ptr = random.NextU32();
        entry.first_word = FirstWord(entry.payload);
        entry.file_type = static_cast<u16>(random.NextU32() & 0xffffu);
        entry.table_unknown = static_cast<u16>(random.NextU32() & 0xffffu);
        archive.entries.push_back(std::move(entry));
    }
    return archive;
}
void CheckReplacedEmi(properties::Random& random, const EmiArchive& archive, const EmiArchive& parsed) {
    const auto count = archive.entries.size();
    auto edited = parsed;
    const auto index = static_cast<usize>(random.Range(0, count - 1));
    const auto replacement = RandomBytes(random, PayloadSize(random));
    ReplaceEmiPayload(edited, index, replacement);
    properties::Check(edited.entries[index].payload == replacement &&
                          edited.entries[index].size == replacement.size() &&
                          edited.entries[index].first_word == FirstWord(replacement),
                      "replacement updates entry fields");
    for (usize i = 0; i < count; ++i) {
        if (i != index)
            properties::Check(SameEntry(edited.entries[i], parsed.entries[i]), "untouched entries stay intact");
    }

    const auto encoded = EncodeEmi(edited);
    const auto reparsed = ParseEmi(encoded);
    properties::Check(SameHeaders(archive, reparsed) && reparsed.entries.size() == count,
                      "headers stay stable on replace");
    usize expected_size = kEmiSectorSize;
    for (usize i = 0; i < count; ++i) {
        const auto& expected_payload = i == index ? replacement : archive.entries[i].payload;
        const auto& result = reparsed.entries[i];
        properties::Check(MatchesLayout(result, archive.entries[i], expected_payload, expected_size),
                          "reparsed entry matches layout");
        if (i != index)
            properties::Check(result.padding == archive.entries[i].padding, "untouched padding stays stable");
        expected_size += Aligned(expected_payload.size());
    }
    expected_size += archive.trailing_padding.size();
    properties::Check(encoded.size() == expected_size && encoded.size() % kEmiSectorSize == 0,
                      "encoded size matches layout");
    properties::Check(EncodeEmi(reparsed) == encoded, "replacement encode-parse-encode is byte stable");
}
} // namespace
namespace properties {
void CheckEmi(Random& random) {
    const auto archive = MakeRandomEmi(random);
    const auto count = archive.entries.size();
    const auto original = EncodeEmi(archive);
    const auto parsed = ParseEmi(original);
    Check(SameHeaders(archive, parsed) && parsed.entries.size() == count, "headers and count survive parse");
    usize offset = kEmiSectorSize;
    for (usize i = 0; i < count; ++i) {
        Check(parsed.entries[i].offset == offset && SameEntry(parsed.entries[i], archive.entries[i]),
              "entry survives parse");
        offset += Aligned(parsed.entries[i].payload.size());
    }
    Check(EncodeEmi(parsed) == original, "untouched encode-parse-encode is byte stable");
    CheckReplacedEmi(random, archive, parsed);
}
} // namespace properties
