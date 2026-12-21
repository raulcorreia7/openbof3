#include <content/retail/emi.hpp>

#include "trial.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {
using namespace content::retail;
std::vector<std::byte> random_bytes(properties::Random& random, std::size_t size) {
    std::vector<std::byte> bytes(size);
    for (auto& value : bytes) value = static_cast<std::byte>(random.next_u32() & 0xffu);
    return bytes;
}
std::size_t aligned(std::size_t size) {
    return (size + emi_sector_size - 1) / emi_sector_size * emi_sector_size;
}
std::uint32_t first_word(std::span<const std::byte> payload) {
    std::uint32_t word = 0;
    for (std::size_t i = 0; i < std::min(payload.size(), std::size_t{4}); ++i)
        word |= std::to_integer<std::uint32_t>(payload[i]) << (i * 8);
    return word;
}
std::size_t payload_size(properties::Random& random) {
    const auto mode = random.range(0, 4);
    if (mode == 0) return 0;
    if (mode == 1) return static_cast<std::size_t>(random.range(1, 64));
    if (mode == 2) return emi_sector_size - 1;
    const auto sectors = mode == 3 ? std::size_t{1} : std::size_t{2};
    return sectors * emi_sector_size + static_cast<std::size_t>(random.range(0, sectors * 80));
}
bool same_entry(const EmiEntry& a, const EmiEntry& b) {
    return a.payload == b.payload && a.padding == b.padding && a.size == b.size && a.first_word == b.first_word &&
           a.ram_ptr == b.ram_ptr && a.file_type == b.file_type && a.table_unknown == b.table_unknown;
}
bool matches_layout(const EmiEntry& entry, const EmiEntry& source, std::span<const std::byte> payload,
                    std::size_t offset) {
    return entry.offset == offset && std::ranges::equal(entry.payload, payload) && entry.size == payload.size() &&
           entry.first_word == first_word(payload) && entry.ram_ptr == source.ram_ptr &&
           entry.file_type == source.file_type && entry.table_unknown == source.table_unknown &&
           entry.padding.size() == aligned(payload.size()) - payload.size();
}
} // namespace
namespace properties {
void check_emi(Random& random) {
    const auto count = static_cast<std::size_t>(random.range(1, 6));
    EmiArchive archive;
    archive.version = random.next_u32();
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding = random_bytes(random, emi_sector_size - emi_header_size - count * emi_toc_entry_size);
    archive.trailing_padding = random_bytes(random, emi_sector_size * static_cast<std::size_t>(random.range(0, 2)));
    archive.entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        EmiEntry entry;
        entry.payload = random_bytes(random, payload_size(random));
        entry.padding = random_bytes(random, aligned(entry.payload.size()) - entry.payload.size());
        entry.size = static_cast<std::uint32_t>(entry.payload.size());
        entry.ram_ptr = random.next_u32();
        entry.first_word = first_word(entry.payload);
        entry.file_type = static_cast<std::uint16_t>(random.next_u32() & 0xffffu);
        entry.table_unknown = static_cast<std::uint16_t>(random.next_u32() & 0xffffu);
        archive.entries.push_back(std::move(entry));
    }
    const auto same_headers = [&](const EmiArchive& other) {
        return archive.version == other.version && archive.magic == other.magic &&
               archive.header_padding == other.header_padding && archive.trailing_padding == other.trailing_padding;
    };

    const auto original = encode_emi(archive);
    const auto parsed = parse_emi(original);
    check(same_headers(parsed) && parsed.entries.size() == count, "headers and count survive parse");
    std::size_t offset = emi_sector_size;
    for (std::size_t i = 0; i < count; ++i) {
        check(parsed.entries[i].offset == offset && same_entry(parsed.entries[i], archive.entries[i]),
              "entry survives parse");
        offset += aligned(parsed.entries[i].payload.size());
    }
    check(encode_emi(parsed) == original, "untouched encode-parse-encode is byte stable");

    auto edited = parsed;
    const auto index = static_cast<std::size_t>(random.range(0, count - 1));
    const auto replacement = random_bytes(random, payload_size(random));
    replace_emi_payload(edited, index, replacement);
    check(edited.entries[index].payload == replacement && edited.entries[index].size == replacement.size() &&
              edited.entries[index].first_word == first_word(replacement),
          "replacement updates entry fields");
    for (std::size_t i = 0; i < count; ++i)
        if (i != index) check(same_entry(edited.entries[i], parsed.entries[i]), "untouched entries stay intact");

    const auto encoded = encode_emi(edited);
    const auto reparsed = parse_emi(encoded);
    check(same_headers(reparsed) && reparsed.entries.size() == count, "headers stay stable on replace");
    std::size_t expected_size = emi_sector_size;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& expected_payload = i == index ? replacement : archive.entries[i].payload;
        const auto& result = reparsed.entries[i];
        check(matches_layout(result, archive.entries[i], expected_payload, expected_size),
              "reparsed entry matches layout");
        if (i != index) check(result.padding == archive.entries[i].padding, "untouched padding stays stable");
        expected_size += aligned(expected_payload.size());
    }
    expected_size += archive.trailing_padding.size();
    check(encoded.size() == expected_size && encoded.size() % emi_sector_size == 0, "encoded size matches layout");
    check(encode_emi(reparsed) == encoded, "replacement encode-parse-encode is byte stable");
}
} // namespace properties
