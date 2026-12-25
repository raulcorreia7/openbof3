#include <bof3/assets/formats/emi.hpp>

#include <cstdlib>
#include <doctest/doctest.h>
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

using namespace bof3::assets::formats;

void Require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

EmiArchive SyntheticArchive() {
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 2 * kEmiTocEntrySize, std::byte{0xd7});
    archive.trailing_padding.assign(kEmiSectorSize, std::byte{0xa5});

    EmiEntry first;
    first.ram_ptr = 0x80100100;
    first.file_type = 0x1234;
    first.first_word = 0x00636261;
    first.table_unknown = 0xa100;
    first.payload = {std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};
    first.padding.assign(kEmiSectorSize - first.payload.size(), std::byte{0x31});

    EmiEntry second;
    second.ram_ptr = 0x80200200;
    second.file_type = 0x4321;
    second.first_word = 0x67666564;
    second.table_unknown = 0xa101;
    second.payload = {std::byte{'d'}, std::byte{'e'}, std::byte{'f'}, std::byte{'g'}, std::byte{'h'}};
    second.padding.assign(kEmiSectorSize - second.payload.size(), std::byte{0x32});

    archive.entries = {std::move(first), std::move(second)};
    return archive;
}

template <typename Callback> void Rejects(Callback&& callback, std::string_view expected) {
    try {
        callback();
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(expected) != std::string_view::npos,
                "EMI rejection had an unexpected diagnostic");
        return;
    }
    Require(false, "invalid EMI archive or edit was accepted");
}

void SyntheticTests() {
    auto original = EncodeEmi(SyntheticArchive());
    // An untouched table can hold a noncanonical copy of the payload prefix.
    original[kEmiHeaderSize + kEmiTocEntrySize + 8] = std::byte{0xfa};
    const auto parsed = ParseEmi(original);
    Require(parsed.version == 0x76543210, "archive version was not retained");
    Require(parsed.entries.size() == 2 && parsed.entries[0].offset == kEmiSectorSize &&
                parsed.entries[1].offset == 2 * kEmiSectorSize,
            "entry offsets were not parsed");
    Require(parsed.entries[0].table_unknown == 0xa100 && parsed.header_padding.front() == std::byte{0xd7} &&
                parsed.entries[0].padding.front() == std::byte{0x31} &&
                parsed.trailing_padding.front() == std::byte{0xa5},
            "unknown table words or padding were not retained");
    Require(EncodeEmi(parsed) == original, "unchanged archive did not round-trip exactly");

    const std::vector<std::byte> replacement{std::byte{'X'}, std::byte{'Y'}, std::byte{'Z'}};
    auto expected = original;
    for (usize i = 0; i < replacement.size(); ++i) {
        expected.at(kEmiSectorSize + i) = replacement[i];
    }
    expected[kEmiHeaderSize + 8] = std::byte{'X'};
    expected[kEmiHeaderSize + 9] = std::byte{'Y'};
    expected[kEmiHeaderSize + 10] = std::byte{'Z'};
    expected[kEmiHeaderSize + 11] = std::byte{0};
    const EmiReplacement same_size{0, replacement};
    Require(RebuildEmi(original, std::span(&same_size, 1)) == expected,
            "same-length edit did not replace payload and first-word table field only");

    std::vector<std::byte> larger(kEmiSectorSize + 2, std::byte{0x44});
    const EmiReplacement changed_size{0, larger};
    const EmiRelocation relocation{1, 0x80400400};
    const auto resized = RebuildEmi(original, std::span(&changed_size, 1), std::span(&relocation, 1));
    const auto resized_archive = ParseEmi(resized);
    Require(resized_archive.entries[0].size == larger.size() &&
                resized_archive.entries[1].offset == 3 * kEmiSectorSize &&
                resized_archive.entries[1].ram_ptr == relocation.ram_ptr,
            "resized entry did not regenerate layout or apply relocation");
    Require(resized_archive.entries[0].first_word == 0x44444444, "resized payload did not update its first-word field");

    auto bad = original;
    bad[8] = std::byte{0};
    Rejects([&] { (void)ParseEmi(bad); }, "bad magic");
    bad = original;
    bad[0] = std::byte{0xff};
    bad[1] = std::byte{0xff};
    bad[2] = std::byte{0xff};
    bad[3] = std::byte{0x7f};
    Rejects([&] { (void)ParseEmi(bad); }, "entry table");
    bad = original;
    bad.pop_back();
    Rejects([&] { (void)ParseEmi(bad); }, "sector aligned");
    const EmiReplacement out_of_range{2, replacement};
    Rejects([&] { (void)RebuildEmi(original, std::span(&out_of_range, 1)); }, "out of range");
    const EmiReplacement duplicate[] = {{0, replacement}, {0, replacement}};
    Rejects([&] { (void)RebuildEmi(original, duplicate); }, "multiple replacements");
}

} // namespace

TEST_CASE("bof3_retail_emi") {
    SyntheticTests();
}
