#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/disc_source.hpp>
#include <bof3/assets/import/field_exits.hpp>
#include <bof3/assets/import/field_placement.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::assets::import;
using namespace bof3::assets::formats;

using core::LoadLe;
using core::ReadLe;
using core::StoreLe;

using Bytes = std::vector<byte>;

constexpr usize kExitRow = 12;
constexpr usize kTablePointer = 0x20;
constexpr usize kTableCount = 0x30;
constexpr u32 kAreas = 200;
constexpr u32 kFirstAreaModule = 52;
constexpr u32 kProgram = kUsaAddresses.modules[6];
constexpr u32 kAreaLoads = 0x8017F974u;
constexpr usize kSectorSize = 2048;

constexpr std::array<u8, 12> kDirectA = {0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0};
constexpr std::array<u8, 12> kDirectB = {1, 0, 1, 0, 128, 1, 0, 2, 1, 2, 5, 0};
constexpr std::array<u8, 12> kConditional = {0, 1, 255, 255, 0, 0, 0, 0, 0, 1, 0, 0};

constexpr usize RowAt(usize index) noexcept {
    return 4 + index * kExitRow;
}

void Put32(Bytes& bytes, usize at, u32 value) {
    StoreLe<u32>(bytes.data() + at, value);
}

void PutRow(Bytes& bytes, usize at, const std::array<u8, 12>& row) {
    for (usize i = 0; i < row.size(); ++i) bytes[at + i] = static_cast<byte>(row[i]);
}

struct Fixture {
    Bytes module;
    usize setup = 0;
    usize load = 0;
    u8 width = 2;
    u8 height = 2;
};

Fixture MakeRows(std::initializer_list<std::array<u8, 12>> rows, usize padding = 8) {
    Fixture fixture;
    const usize table_end = 4 + rows.size() * kExitRow;
    fixture.setup = (table_end + padding + 3) & ~usize{3};
    fixture.load = fixture.setup + 16;
    fixture.module.assign(fixture.load + 52, byte{0});
    Put32(fixture.module, 0, kFirstAreaModule);
    usize at = 4;
    for (const auto& row : rows) {
        PutRow(fixture.module, at, row);
        at += kExitRow;
    }
    Put32(fixture.module, fixture.load, kProgram + static_cast<u32>(fixture.setup));
    Put32(fixture.module, fixture.load + kTablePointer, kProgram + 4);
    fixture.module[fixture.load + kTableCount] = static_cast<byte>(rows.size() - 1);
    return fixture;
}

Fixture MakeFixture() {
    return MakeRows({kDirectA, kDirectB, kConditional});
}

bool ValidExitChanges(std::span<const byte> original, std::span<const byte> candidate, usize setup, usize load,
                      u8 width, u8 height) {
    Bytes copy(original.begin(), original.end());
    const bool ok = ApplyExitChanges(copy, candidate, setup, load, width, height);
    if (ok) {
        CHECK(std::ranges::equal(std::span(copy).first(setup), candidate.first(setup)));
        CHECK(std::ranges::equal(std::span(copy).subspan(setup), original.subspan(setup)));
    } else {
        CHECK(std::ranges::equal(copy, original));
    }
    return ok;
}

bool Valid(const Fixture& fixture, const Bytes& candidate) {
    return ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(candidate), fixture.setup,
                            fixture.load, fixture.width, fixture.height);
}

void CopyRow(const Bytes& original, Bytes& candidate, usize recipient, usize donor) {
    const auto to = RowAt(recipient);
    const auto from = RowAt(donor);
    for (usize i = 2; i < 8; ++i) candidate[to + i] = original[from + i];
    candidate[to + 10] = original[from + 10];
}

TEST_CASE("Field exits accept only exact original destination copies") {
    const auto fixture = MakeFixture();
    const auto original = fixture.module;
    CHECK(Valid(fixture, original));

    auto candidate = original;
    CopyRow(original, candidate, 0, 1);
    REQUIRE(candidate != original);
    CHECK(Valid(fixture, candidate));

    auto swapped = original;
    CopyRow(original, swapped, 0, 1);
    CopyRow(original, swapped, 1, 0);
    CHECK(Valid(fixture, swapped));
}

TEST_CASE("Field exits reject arbitrary destinations, control bytes and layout changes") {
    const auto fixture = MakeFixture();
    const auto original = fixture.module;
    const auto rejects = [&](const Bytes& candidate) { CHECK_FALSE(Valid(fixture, candidate)); };

    auto candidate = original;
    candidate[RowAt(0) + 2] = byte{99};
    rejects(candidate);

    candidate = original;
    CopyRow(original, candidate, 0, 1);
    candidate[RowAt(0) + 4] ^= byte{1}; // Fractional fixed-point destination.
    rejects(candidate);

    candidate = original;
    CopyRow(original, candidate, 0, 1);
    candidate[RowAt(0) + 10] = byte{4};
    rejects(candidate);

    for (const usize offset : {usize{0}, usize{1}, usize{8}, usize{9}, usize{11}}) {
        candidate = original;
        candidate[RowAt(0) + offset] ^= byte{1};
        rejects(candidate);
    }

    candidate = original;
    candidate[RowAt(0) + 2] = byte{200};
    rejects(candidate);

    candidate = original;
    candidate[RowAt(0) + 10] = byte{8};
    rejects(candidate);

    candidate = original;
    CopyRow(original, candidate, 0, 1);
    candidate[RowAt(1) + 2] ^= byte{1};
    rejects(candidate);

    for (const usize offset : {usize{0}, usize{40}, fixture.setup - 1}) {
        candidate = original;
        candidate[offset] ^= byte{1};
        rejects(candidate);
    }
    for (const usize offset : {usize{0}, kTablePointer, usize{0x24}, usize{0x28}, kTableCount}) {
        candidate = original;
        candidate[fixture.load + offset] ^= byte{1};
        rejects(candidate);
    }

    candidate = original;
    CopyRow(original, candidate, 0, 1);
    candidate[40] ^= byte{1};
    rejects(candidate);
}

TEST_CASE("Field exits require distinct original direct destinations") {
    const auto single = MakeRows({kDirectA});
    CHECK(Valid(single, single.module));
    auto candidate = single.module;
    for (usize i = 2; i < 8; ++i) candidate[RowAt(0) + i] = static_cast<byte>(kDirectB[i]);
    candidate[RowAt(0) + 10] = static_cast<byte>(kDirectB[10]);
    CHECK_FALSE(Valid(single, candidate));

    const auto duplicate = MakeRows({kDirectA, kDirectA});
    CHECK(Valid(duplicate, duplicate.module));
    candidate = duplicate.module;
    for (usize i = 2; i < 8; ++i) candidate[RowAt(1) + i] = static_cast<byte>(kDirectB[i]);
    candidate[RowAt(1) + 10] = static_cast<byte>(kDirectB[10]);
    CHECK_FALSE(Valid(duplicate, candidate));

    const auto conditional_only = MakeRows({kDirectA, kConditional});
    CHECK(Valid(conditional_only, conditional_only.module));
    candidate = conditional_only.module;
    for (usize i = 2; i < 8; ++i) candidate[RowAt(0) + i] = static_cast<byte>(kDirectB[i]);
    candidate[RowAt(0) + 10] = static_cast<byte>(kDirectB[10]);
    CHECK_FALSE(Valid(conditional_only, candidate));

    const auto fixture = MakeFixture();
    candidate = fixture.module;
    CopyRow(fixture.module, candidate, 2, 1);
    CHECK_FALSE(Valid(fixture, candidate));
}

TEST_CASE("Field exits ignore rows with invalid control bytes and ranges") {
    constexpr std::array<std::array<u8, 12>, 9> kInvalidRows = {{
        {0, 0, 2, 0, 0, 1, 0, 1, 2, 1, 1, 0},   // vertical flag outside 0/1
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 0, 1, 0},   // no span
        {2, 0, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},   // x outside the map
        {0, 2, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},   // y outside the map
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 3, 1, 0},   // span crosses the map edge
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 1, 8, 0},   // facing outside 0..7
        {0, 0, 200, 0, 0, 1, 0, 1, 0, 1, 1, 0}, // target area outside 0..199
        {0, 0, 0, 0, 128, 1, 0, 2, 0, 1, 1, 0}, // same-area target outside the map
        {0, 0, 2, 0, 1, 0, 0, 1, 0, 1, 1, 0},   // fractional fixed-point destination
    }};
    for (const auto& row : kInvalidRows) {
        const auto fixture = MakeRows({kDirectA, kDirectB, row});
        CHECK(Valid(fixture, fixture.module));

        auto candidate = fixture.module;
        CopyRow(fixture.module, candidate, 2, 1);
        CHECK_FALSE(Valid(fixture, candidate));

        candidate = fixture.module;
        CopyRow(fixture.module, candidate, 0, 2);
        CHECK_FALSE(Valid(fixture, candidate));

        candidate = fixture.module;
        CopyRow(fixture.module, candidate, 0, 1);
        CHECK(Valid(fixture, candidate));
    }
}

TEST_CASE("Field exits reject malformed tables, invalid ranges and size changes") {
    const auto fixture = MakeFixture();
    const auto rejects_edit = [&](const Fixture& altered) {
        auto candidate = altered.module;
        candidate[0] ^= byte{1};
        CHECK_FALSE(Valid(altered, candidate));
    };

    const auto with_pointer = [&](u32 address) {
        auto altered = MakeFixture();
        Put32(altered.module, altered.load + kTablePointer, address);
        return altered;
    };
    rejects_edit(with_pointer(kProgram - 4u));
    rejects_edit(with_pointer(kProgram + static_cast<u32>(fixture.module.size())));
    rejects_edit(with_pointer(kProgram + 6u));
    rejects_edit(with_pointer(kProgram));
    rejects_edit(with_pointer(kProgram + static_cast<u32>(fixture.setup)));
    rejects_edit(with_pointer(kProgram + static_cast<u32>(fixture.load)));

    auto overflow = MakeFixture();
    overflow.module[overflow.load + kTableCount] = byte{3};
    rejects_edit(overflow);

    auto truncated = MakeFixture();
    truncated.module.resize(truncated.load + kTableCount);
    rejects_edit(truncated);

    auto no_header = MakeFixture();
    Put32(no_header.module, 0, 0);
    rejects_edit(no_header);

    auto boundary = MakeRows({kDirectA, kDirectB}, 0);
    CHECK(Valid(boundary, boundary.module));
    auto boundary_edit = boundary.module;
    CopyRow(boundary.module, boundary_edit, 0, 1);
    CHECK(Valid(boundary, boundary_edit));

    auto candidate = fixture.module;
    candidate.pop_back();
    CHECK_FALSE(Valid(fixture, candidate));
    candidate = fixture.module;
    candidate.push_back(byte{0});
    CHECK_FALSE(Valid(fixture, candidate));

    CHECK_FALSE(ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(fixture.module), 0,
                                 fixture.load, fixture.width, fixture.height));
    CHECK_FALSE(ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(fixture.module), 3,
                                 fixture.load, fixture.width, fixture.height));
    CHECK_FALSE(ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(fixture.module), 6,
                                 fixture.load, fixture.width, fixture.height));
    CHECK_FALSE(ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(fixture.module),
                                 fixture.load, fixture.load, fixture.width, fixture.height));
    CHECK_FALSE(ValidExitChanges(std::span<const byte>(fixture.module), std::span<const byte>(fixture.module),
                                 fixture.setup, static_cast<usize>(fixture.module.size()), fixture.width,
                                 fixture.height));
}

TEST_CASE("Field exits apply original donor operands and preserve the source on failure") {
    const auto fixture = MakeFixture();

    auto swapped = fixture.module;
    CopyRow(fixture.module, swapped, 0, 1);
    CopyRow(fixture.module, swapped, 1, 0);
    auto applied = fixture.module;
    REQUIRE(ApplyExitChanges(std::span<byte>(applied), std::span<const byte>(swapped), fixture.setup, fixture.load,
                             fixture.width, fixture.height));
    CHECK(applied == swapped);

    auto shared = MakeRows({kDirectA, kDirectB});
    for (const usize offset : {usize{0}, usize{1}, usize{8}, usize{9}, usize{11}}) {
        shared.module[RowAt(1) + offset] = shared.module[RowAt(0) + offset];
    }
    auto donor_copy = shared.module;
    const auto shared_row1 = static_cast<isize>(RowAt(1));
    const auto shared_row0 = static_cast<isize>(RowAt(0));
    std::ranges::copy_n(shared.module.begin() + shared_row1, kExitRow, donor_copy.begin() + shared_row0);
    REQUIRE(donor_copy != shared.module);
    CHECK(Valid(shared, donor_copy));
    auto shared_applied = shared.module;
    REQUIRE(ApplyExitChanges(std::span<byte>(shared_applied), std::span<const byte>(donor_copy), shared.setup,
                             shared.load, shared.width, shared.height));
    CHECK(shared_applied == donor_copy);

    const auto original_fixture = MakeFixture();
    auto full_donor = original_fixture.module;
    const auto row1 = static_cast<isize>(RowAt(1));
    const auto row0 = static_cast<isize>(RowAt(0));
    std::ranges::copy_n(original_fixture.module.begin() + row1, kExitRow, full_donor.begin() + row0);
    CHECK_FALSE(Valid(original_fixture, full_donor));
    auto untouched = original_fixture.module;
    CHECK_FALSE(ApplyExitChanges(std::span<byte>(untouched), std::span<const byte>(full_donor), original_fixture.setup,
                                 original_fixture.load, original_fixture.width, original_fixture.height));
    CHECK(untouched == original_fixture.module);

    auto noncanonical = swapped;
    noncanonical[RowAt(0) + 4] ^= byte{1};
    auto still_untouched = fixture.module;
    CHECK_FALSE(ApplyExitChanges(std::span<byte>(still_untouched), std::span<const byte>(noncanonical), fixture.setup,
                                 fixture.load, fixture.width, fixture.height));
    CHECK(still_untouched == fixture.module);
}

struct Target {
    u16 area;
    u16 x2;
    u16 y2;
    u8 facing;

    bool operator==(const Target&) const = default;
};

u8 Octet(std::span<const byte> data, usize at) noexcept {
    return std::to_integer<u8>(data[at]);
}

std::optional<usize> Pointer(std::span<const byte> data, usize at) noexcept {
    const auto word = ReadLe<u32>(data, at);
    if (!word || *word < kProgram) return std::nullopt;
    const auto offset = static_cast<u64>(*word - kProgram);
    if (offset >= static_cast<u64>(data.size())) return std::nullopt;
    return static_cast<usize>(offset);
}

Target ReadTarget(std::span<const byte> bytes) noexcept {
    const auto x2 = static_cast<u16>(LoadLe<u16>(bytes.data() + 2) >> 7u);
    const auto y2 = static_cast<u16>(LoadLe<u16>(bytes.data() + 4) >> 7u);
    return {LoadLe<u16>(bytes.data()), x2, y2, Octet(bytes, 8)};
}

std::optional<Target> DirectTarget(std::span<const byte> module, usize at, u32 source, u8 width, u8 height) noexcept {
    const auto x = Octet(module, at);
    const auto y = Octet(module, at + 1);
    const auto span = Octet(module, at + 9);
    if (x >= width || y >= height || span == 0) return std::nullopt;

    const auto vertical = Octet(module, at + 8);
    if (vertical == 0) {
        if (span > static_cast<u32>(width) - x) return std::nullopt;
    } else if (vertical == 1) {
        if (span > static_cast<u32>(height) - y) return std::nullopt;
    } else {
        return std::nullopt;
    }
    if (((Octet(module, at + 4) | Octet(module, at + 6)) & 127u) != 0) return std::nullopt;

    const auto target = ReadTarget(module.subspan(at + 2, 10));
    if (static_cast<u32>(target.area) >= kAreas || (static_cast<u32>(target.facing) & 15u) >= 8u) return std::nullopt;
    if (target.area == source) {
        const auto cell_x = (static_cast<u32>(target.x2) + 1u) / 2u;
        const auto cell_y = (static_cast<u32>(target.y2) + 1u) / 2u;
        if (cell_x >= width || cell_y >= height) return std::nullopt;
    }
    return target;
}

std::optional<usize> ChoiceCount(std::span<const byte> module, usize load, usize index) noexcept {
    const auto pointers = Pointer(module, load + 0x24);
    const auto counts = Pointer(module, load + 0x28);
    if (!pointers || !counts || *counts >= module.size() || index >= module.size() - *counts) return std::nullopt;
    const auto at = Pointer(module, *pointers + index * sizeof(u32));
    if (!at) return std::nullopt;
    const auto rows = static_cast<usize>(Octet(module, *counts + index)) + 1;
    if (*at > module.size() || rows > (module.size() - *at) / 10) return std::nullopt;
    return rows;
}

struct TableInfo {
    usize start = 0;
    usize rows = 0;
    std::vector<std::optional<Target>> originals;
    std::vector<bool> editable;
    std::vector<bool> conditional;
    std::vector<usize> choices;
};

TableInfo InspectTable(std::span<const byte> module, usize load, usize setup, u32 source, u8 width, u8 height) {
    TableInfo info;
    if (load + kTableCount >= module.size()) return info;
    const auto count = static_cast<usize>(Octet(module, load + kTableCount)) + 1;
    const auto start = Pointer(module, load + kTablePointer);
    if (!start) return info;
    const auto table_bytes = count * kExitRow;
    if (*start < 4 || *start % 4 != 0 || *start > setup || table_bytes > setup - *start) return info;

    info.start = *start;
    info.rows = count;
    info.originals.resize(count);
    info.editable.assign(count, false);
    info.conditional.assign(count, false);
    info.choices.assign(count, 0);
    for (usize i = 0; i < count; ++i) {
        const auto at = info.start + i * kExitRow;
        if (LoadLe<u16>(module.data() + at + 2) == 0xFFFFu) {
            info.conditional[i] = true;
            const auto index = static_cast<usize>(LoadLe<u16>(module.data() + at + 4));
            info.choices[i] = ChoiceCount(module, load, index).value_or(0);
        } else {
            info.originals[i] = DirectTarget(module, at, source, width, height);
        }
    }
    bool alternatives = false;
    std::optional<Target> first;
    for (const auto& target : info.originals) {
        if (!target) continue;
        if (!first) {
            first = *target;
        } else if (!(*target == *first)) {
            alternatives = true;
            break;
        }
    }
    for (usize i = 0; i < count; ++i) info.editable[i] = alternatives && info.originals[i].has_value();
    return info;
}

struct AreaLayout {
    usize setup;
    usize load;
};

std::optional<u32> ReadAreaLoadAddress(std::span<const byte> executable, u32 area) noexcept {
    constexpr std::array<u8, 8> kMagic = {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'};
    if (executable.size() < kSectorSize) return std::nullopt;
    for (usize i = 0; i < kMagic.size(); ++i) {
        if (Octet(executable, i) != kMagic[i]) return std::nullopt;
    }
    const auto base = LoadLe<u32>(executable.data() + 0x18);
    if (base > kAreaLoads) return std::nullopt;
    const auto offset =
        static_cast<u64>(kSectorSize) + static_cast<u64>(kAreaLoads - base) + static_cast<u64>(area) * sizeof(u32);
    if (offset % sizeof(u32) != 0 || offset > executable.size() ||
        executable.size() - static_cast<usize>(offset) < sizeof(u32)) {
        return std::nullopt;
    }
    return LoadLe<u32>(executable.data() + static_cast<usize>(offset));
}

std::optional<AreaLayout> FindAreaLayout(std::span<const byte> module, std::span<const byte> executable,
                                         u32 area) noexcept {
    if (module.size() < sizeof(u32)) return std::nullopt;
    const auto load_address = ReadAreaLoadAddress(executable, area);
    if (!load_address || *load_address < kProgram) return std::nullopt;
    const auto load64 = static_cast<u64>(*load_address - kProgram);
    if (load64 >= module.size() || module.size() - static_cast<usize>(load64) < sizeof(u32)) return std::nullopt;
    const auto load = static_cast<usize>(load64);
    if (load % sizeof(u32) != 0 || LoadLe<u32>(module.data()) != kFirstAreaModule + area) return std::nullopt;

    const auto setup_address = LoadLe<u32>(module.data() + load);
    if (setup_address < kProgram) return std::nullopt;
    const auto setup64 = static_cast<u64>(setup_address - kProgram);
    if (setup64 < sizeof(u32) || setup64 >= load64 || setup64 % sizeof(u32) != 0) return std::nullopt;
    return AreaLayout{static_cast<usize>(setup64), load};
}

const EmiEntry* UniqueEntry(const EmiArchive& archive, u32 address) {
    const EmiEntry* found = nullptr;
    for (const auto& entry : archive.entries) {
        if (entry.file_type != 0 || entry.ram_ptr != address) continue;
        if (found) return nullptr;
        found = &entry;
    }
    return found;
}

TEST_CASE("Field exits match all 200 retail area archives") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') {
        std::cout << "[games_bof3_field_exits] BOF3_DISC unset; skipping retail area exit comparison.\n";
        return;
    }
    DiscSource disc;
    REQUIRE(disc.Open(source).has_value());
    const auto executable = disc.ReadFile("slus_004.22");
    REQUIRE(executable.has_value());

    std::array<std::string, kAreas> paths;
    std::array<bool, kAreas> seen{};
    usize matched = 0;
    for (const auto& entry : disc.ListFiles(".emi")) {
        u32 area{};
        if (!CanonicalFieldArea(entry.path, area)) continue;
        REQUIRE(area < kAreas);
        REQUIRE_FALSE(seen[area]);
        paths[area] = entry.path;
        seen[area] = true;
        ++matched;
    }
    REQUIRE(matched == static_cast<usize>(kAreas));
    for (const bool present : seen) REQUIRE(present);

    usize rows_total = 0;
    usize conditional_total = 0;
    usize choices_total = 0;
    usize editable_total = 0;
    for (u32 area = 0; area < kAreas; ++area) {
        const auto raw = disc.ReadFile(paths[area]);
        REQUIRE(raw.has_value());
        const auto archive = ParseEmi(std::span<const byte>(*raw));
        const auto* module_entry = UniqueEntry(archive, kProgram);
        const auto* map_entry = UniqueEntry(archive, kUsaAddresses.map);
        REQUIRE(module_entry != nullptr);
        REQUIRE(map_entry != nullptr);
        const auto module = std::span<const byte>(module_entry->payload);
        const auto map = ParseArea(std::span<const byte>(map_entry->payload));
        const auto width = map.Layout().width;
        const auto height = map.Layout().height;
        const auto layout = FindAreaLayout(module, std::span<const byte>(*executable), area);
        REQUIRE(layout.has_value());
        REQUIRE(ValidExitChanges(module, module, layout->setup, layout->load, width, height));

        const auto table = InspectTable(module, layout->load, layout->setup, area, width, height);
        rows_total += table.rows;
        for (usize i = 0; i < table.rows; ++i) {
            const auto at = table.start + i * kExitRow;
            if (table.conditional[i]) {
                ++conditional_total;
                choices_total += table.choices[i];
            }
            if (table.editable[i]) ++editable_total;

            auto candidate = Bytes(module.begin(), module.end());
            candidate[at + 11] ^= byte{1};
            CHECK_MESSAGE(!ValidExitChanges(module, candidate, layout->setup, layout->load, width, height),
                          "area " << area << " row " << i << " padding");
            if (!table.editable[i]) continue;

            const auto target = *table.originals[i];
            usize donor_index = table.rows;
            for (usize j = 0; j < table.rows; ++j) {
                if (table.originals[j] && !(*table.originals[j] == target)) {
                    donor_index = j;
                    break;
                }
            }
            REQUIRE(donor_index < table.rows);
            const auto donor_at = table.start + donor_index * kExitRow;
            auto edited = Bytes(module.begin(), module.end());
            for (usize k = 2; k < 8; ++k) edited[at + k] = module[donor_at + k];
            edited[at + 10] = module[donor_at + 10];
            CHECK_MESSAGE(ValidExitChanges(module, edited, layout->setup, layout->load, width, height),
                          "area " << area << " row " << i << " copy");
        }
    }
    CHECK(rows_total == 1538u);
    CHECK(conditional_total == 14u);
    CHECK(choices_total == 32u);
    CHECK(editable_total == 1492u);
}

} // namespace
