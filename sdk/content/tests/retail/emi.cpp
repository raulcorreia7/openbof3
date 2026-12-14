#include <doctest/doctest.h>

#include "content/retail/emi.hpp"

#include <cstdlib>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG > 202002L, "Content requires C++23");
#else
static_assert(__cplusplus > 202002L, "Content requires C++23");
#endif

namespace {

using namespace content::retail;

void require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

EmiArchive synthetic_archive() {
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(emi_sector_size - emi_header_size - 2 * emi_toc_entry_size,
                                  std::byte{0xd7});
    archive.trailing_padding.assign(emi_sector_size, std::byte{0xa5});

    EmiEntry first;
    first.ram_ptr = 0x80100100;
    first.file_type = 0x1234;
    first.first_word = 0x00636261;
    first.table_unknown = 0xa100;
    first.payload = {std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};
    first.padding.assign(emi_sector_size - first.payload.size(), std::byte{0x31});

    EmiEntry second;
    second.ram_ptr = 0x80200200;
    second.file_type = 0x4321;
    second.first_word = 0x67666564;
    second.table_unknown = 0xa101;
    second.payload = {std::byte{'d'}, std::byte{'e'}, std::byte{'f'}, std::byte{'g'}, std::byte{'h'}};
    second.padding.assign(emi_sector_size - second.payload.size(), std::byte{0x32});

    archive.entries = {std::move(first), std::move(second)};
    return archive;
}

template <typename Callback>
void rejects(Callback&& callback, std::string_view expected) {
    try {
        callback();
    } catch (const std::exception& error) {
        require(std::string_view(error.what()).find(expected) != std::string_view::npos,
                "EMI rejection had an unexpected diagnostic");
        return;
    }
    require(false, "invalid EMI archive or edit was accepted");
}

void synthetic_tests() {
    auto original = encode_emi(synthetic_archive());
    // An untouched table can hold a noncanonical copy of the payload prefix.
    original[emi_header_size + emi_toc_entry_size + 8] = std::byte{0xfa};
    const auto parsed = parse_emi(original);
    require(parsed.version == 0x76543210, "archive version was not retained");
    require(parsed.entries.size() == 2 && parsed.entries[0].offset == emi_sector_size &&
                parsed.entries[1].offset == 2 * emi_sector_size,
            "entry offsets were not parsed");
    require(parsed.entries[0].table_unknown == 0xa100 &&
                parsed.header_padding.front() == std::byte{0xd7} &&
                parsed.entries[0].padding.front() == std::byte{0x31} &&
                parsed.trailing_padding.front() == std::byte{0xa5},
            "unknown table words or padding were not retained");
    require(encode_emi(parsed) == original, "unchanged archive did not round-trip exactly");

    const std::vector<std::byte> replacement{std::byte{'X'}, std::byte{'Y'}, std::byte{'Z'}};
    auto expected = original;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        expected.at(emi_sector_size + i) = replacement[i];
    }
    expected[emi_header_size + 8] = std::byte{'X'};
    expected[emi_header_size + 9] = std::byte{'Y'};
    expected[emi_header_size + 10] = std::byte{'Z'};
    expected[emi_header_size + 11] = std::byte{0};
    const EmiReplacement same_size{0, replacement};
    require(rebuild_emi(original, std::span(&same_size, 1)) == expected,
            "same-length edit did not replace payload and first-word table field only");

    std::vector<std::byte> larger(emi_sector_size + 2, std::byte{0x44});
    const EmiReplacement changed_size{0, larger};
    const EmiRelocation relocation{1, 0x80400400};
    const auto resized = rebuild_emi(original, std::span(&changed_size, 1), std::span(&relocation, 1));
    const auto resized_archive = parse_emi(resized);
    require(resized_archive.entries[0].size == larger.size() &&
                resized_archive.entries[1].offset == 3 * emi_sector_size &&
                resized_archive.entries[1].ram_ptr == relocation.ram_ptr,
            "resized entry did not regenerate layout or apply relocation");
    require(resized_archive.entries[0].first_word == 0x44444444,
            "resized payload did not update its first-word field");

    auto bad = original;
    bad[8] = std::byte{0};
    rejects([&] { (void)parse_emi(bad); }, "bad magic");
    bad = original;
    bad[0] = std::byte{0xff};
    bad[1] = std::byte{0xff};
    bad[2] = std::byte{0xff};
    bad[3] = std::byte{0x7f};
    rejects([&] { (void)parse_emi(bad); }, "entry table");
    bad = original;
    bad.pop_back();
    rejects([&] { (void)parse_emi(bad); }, "sector aligned");
    const EmiReplacement out_of_range{2, replacement};
    rejects([&] { (void)rebuild_emi(original, std::span(&out_of_range, 1)); }, "out of range");
    const EmiReplacement duplicate[] = {{0, replacement}, {0, replacement}};
    rejects([&] { (void)rebuild_emi(original, duplicate); }, "multiple replacements");
}

} // namespace

TEST_CASE("sdk_content_retail_emi") {
    synthetic_tests();
}
