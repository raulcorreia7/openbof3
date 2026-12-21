#pragma once

#include <bof3/legacy/virtual_emi.hpp>
#include <bof3/session_media.hpp>
#include <bof3/types.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/resources.hpp>
#include <foundation/io/vfs.hpp>

#include "../../src/field_placement.hpp"
#include "../../src/session_media.hpp"

#include <cstddef>
#include <doctest/doctest.h>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::legacy::test_fixture {

using namespace bof3;
using namespace content::retail;

using foundation::io::make_memory_mount;
using foundation::io::mount;
using foundation::io::named_bytes;
using foundation::io::vfs;

inline constexpr std::string_view kArchive = "bin/area001.emi";
inline constexpr std::string_view kNestedArchive = "bin/world00/area002.emi";
inline constexpr std::string_view kAreaArchive = "bin/world00/area001.emi";
inline constexpr std::string_view kPinnedExe = "SLUS_004.22";
inline constexpr u32 kAreaIndex = 1;
inline constexpr u32 kProgram = 0x801F2C00u;
inline constexpr u32 kAreaLoads = 0x8017F974u;
inline constexpr u32 kExeBase = 0x8017F800u;
inline constexpr usize kSectorSize = 2048u;
inline constexpr usize kModuleOffsetSetup = 0x40;
inline constexpr usize kModuleOffsetLoad = 0x100;
inline constexpr usize kModuleBytes = 0x200;
inline constexpr usize kActorOffset = kModuleOffsetSetup + 3;
inline constexpr usize kPropOffset = kActorOffset + 17;
inline constexpr usize kNpcOffset = kPropOffset + 7;
inline constexpr usize kTerminatorOffset = kNpcOffset + 16;
inline constexpr usize kAreaCellsSlot = 1;
inline constexpr usize kAreaModuleSlot = 3;

enum Slot : u8 {
    kMessageSlot = 0,
    kResourceSlot,
    kCodeSlot,
    kAuxSlot,
    kReserveSlot,
    kUnknownSlot,
    kSlotCount,
};

inline std::vector<std::byte> to_bytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (usize i = 0; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

inline std::vector<std::byte> fill(usize size, std::byte value) {
    return std::vector<std::byte>(size, value);
}

inline u32 first_word(std::span<const std::byte> payload) {
    u32 word = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) {
        word |= std::to_integer<u32>(payload[i]) << (i * 8);
    }
    return word;
}

inline std::string overlay_path(std::string_view archive, usize slot) {
    return "emi/" + std::string(archive) + "/" + std::to_string(slot) + ".bin";
}

inline MessageTable text_table(std::string_view first, std::string_view second) {
    return {std::vector<std::optional<usize>>{std::optional<usize>{0}, std::optional<usize>{1}},
            std::vector<std::vector<std::byte>>{to_bytes(first), to_bytes(second)}};
}

struct BasePayloads {
    std::vector<std::byte> messages;
    std::vector<std::byte> resources;
    std::vector<std::byte> code;
    std::vector<std::byte> auxiliary;
    std::vector<std::byte> reserve;
    std::vector<std::byte> unclassified;
};

inline BasePayloads default_payloads() {
    return {
        encode_messages(text_table("hello", "world")),
        encode_resources(ResourceTable{text_table("one", "two"), text_table("three", "four")}),
        to_bytes("module-bytes"),
        to_bytes("aux-bytes"),
        fill(8, std::byte{}),
        to_bytes("mystery"),
    };
}

inline std::vector<std::byte> make_archive(const BasePayloads& payloads) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(emi_sector_size - emi_header_size - kSlotCount * emi_toc_entry_size, std::byte{0xd7});
    archive.trailing_padding.assign(emi_sector_size, std::byte{0xa5});

    const auto append = [&](const std::vector<std::byte>& payload, u32 address, std::byte padding_fill, u16 unknown) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.file_type = 0;
        entry.first_word = first_word(payload);
        entry.table_unknown = unknown;
        entry.payload = payload;
        entry.padding.assign(emi_sector_size - payload.size(), padding_fill);
        archive.entries.push_back(std::move(entry));
    };
    append(payloads.messages, usa_addresses.messages, std::byte{0x41}, 0xa100);
    append(payloads.resources, usa_addresses.resources, std::byte{0x42}, 0xa101);
    append(payloads.code, usa_addresses.game, std::byte{0x43}, 0xa102);
    append(payloads.auxiliary, usa_addresses.auxiliary, std::byte{0x44}, 0xa103);
    append(payloads.reserve, usa_addresses.game, std::byte{0x45}, 0xa104);
    append(payloads.unclassified, 0x12345678u, std::byte{0x46}, 0xa105);
    return encode_emi(archive);
}

struct DiscFixture {
    std::map<std::string, std::vector<std::byte>> archives;
    usize budget{SessionDisc::default_budget};
    u32 archive_reads{};
    i32 replace_calls = 0;
    std::vector<std::pair<std::string, std::vector<std::byte>>> published;
};

inline bool read_archive(void* source, std::string_view path, usize available, std::vector<std::byte>& out,
                         std::string& error) noexcept {
    auto& disc = *static_cast<DiscFixture*>(source);
    try {
        const auto found = disc.archives.find(std::string(path));
        if (found == disc.archives.end()) {
            error = "missing archive " + std::string(path);
            return false;
        }
        if (found->second.size() > available) {
            error = "staged archive budget exceeded";
            return false;
        }
        ++disc.archive_reads;
        out = found->second;
        return true;
    } catch (...) {
        error = "test read failed";
        return false;
    }
}

inline bool replace_archives(void* source, std::span<const SessionArchive> archives, std::string& error) noexcept {
    auto& disc = *static_cast<DiscFixture*>(source);
    try {
        ++disc.replace_calls;
        std::vector<std::pair<std::string, std::vector<std::byte>>> published;
        published.reserve(archives.size());
        for (const auto& archive : archives) {
            published.emplace_back(std::string(archive.path),
                                   std::vector<std::byte>(archive.bytes.begin(), archive.bytes.end()));
        }
        disc.published = std::move(published);
        return true;
    } catch (...) {
        error = "test publish failed";
        return false;
    }
}

inline SessionDisc make_disc(DiscFixture& fixture) {
    return {&fixture, &read_archive, &replace_archives, fixture.budget};
}

inline std::shared_ptr<const mount> layer(std::initializer_list<named_bytes> files) {
    auto made = make_memory_mount(std::vector<named_bytes>(files));
    REQUIRE(made.has_value());
    return *made;
}

inline vfs make_vfs(std::initializer_list<named_bytes> files) {
    vfs table;
    table.add(layer(files));
    return table;
}

struct LoadOutcome {
    bool ok = false;
    std::string error;
};

inline LoadOutcome load(DiscFixture& fixture, const vfs& files) {
    const SessionDisc disc = make_disc(fixture);
    LoadOutcome outcome;
    outcome.ok = load_session_media(disc, files, outcome.error);
    return outcome;
}

inline void check_preserved(const std::vector<std::byte>& original_bytes, const std::vector<std::byte>& published,
                            std::span<const EmiReplacement> replacements) {
    const auto original = parse_emi(original_bytes);
    const auto resolved = parse_emi(published);
    REQUIRE(published.size() == original_bytes.size());
    std::vector<bool> changed(original_bytes.size(), false);

    for (const auto& replacement : replacements) {
        const auto& entry = original.entries[replacement.index];
        REQUIRE(entry.payload.size() == replacement.payload.size());
        const auto offset = static_cast<usize>(entry.offset);
        for (usize i = 0; i < replacement.payload.size(); ++i) changed[offset + i] = true;
        const auto table_at = emi_header_size + replacement.index * emi_toc_entry_size;
        for (usize i = 0; i < 4; ++i) changed[table_at + 8 + i] = true;

        const auto& updated = resolved.entries[replacement.index];
        CHECK(updated.offset == entry.offset);
        CHECK(updated.size == static_cast<u32>(replacement.payload.size()));
        CHECK(updated.first_word == first_word(replacement.payload));
        CHECK(updated.ram_ptr == entry.ram_ptr);
        CHECK(updated.file_type == entry.file_type);
        CHECK(updated.table_unknown == entry.table_unknown);
        CHECK(updated.payload == std::vector<std::byte>(replacement.payload.begin(), replacement.payload.end()));
        CHECK(updated.padding == entry.padding);
    }

    for (usize i = 0; i < original_bytes.size(); ++i) {
        if (!changed[i]) CHECK(published[i] == original_bytes[i]);
    }
    CHECK(resolved.version == original.version);
    CHECK(resolved.header_padding == original.header_padding);
    CHECK(resolved.trailing_padding == original.trailing_padding);
}

inline void check_rejects(const BasePayloads& payloads, const vfs& files) {
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), make_archive(payloads));
    const auto result = load(disc, files);
    CHECK_FALSE(result.ok);
    CHECK_FALSE(result.error.empty());
    CHECK(disc.replace_calls == 0);
    CHECK(disc.published.empty());
}

inline usize field_table_offset(u32 area, u32 base = kExeBase) noexcept {
    return kSectorSize + static_cast<usize>(kAreaLoads - base) + static_cast<usize>(area) * sizeof(u32);
}

inline void put_le16(std::vector<std::byte>& out, usize at, u16 value) {
    out[at] = static_cast<std::byte>(value);
    out[at + 1] = static_cast<std::byte>(value >> 8u);
}

inline void put_le32(std::vector<std::byte>& out, usize at, u32 value) {
    for (usize i = 0; i < 4; ++i) out[at + i] = static_cast<std::byte>(value >> (i * 8u));
}

inline void put_be16(std::vector<std::byte>& out, usize at, u16 value) {
    out[at] = static_cast<std::byte>(value >> 8u);
    out[at + 1] = static_cast<std::byte>(value);
}

inline void put_bytes(std::vector<std::byte>& out, usize at, std::initializer_list<u8> values) {
    for (const auto value : values) out[at++] = static_cast<std::byte>(value);
}

inline std::vector<std::byte> make_field_map(usize width, usize height) {
    constexpr usize header = 48;
    const usize count = width * height;
    const auto align4 = [](usize value) { return (value + 3) & ~usize{3}; };
    std::vector<std::byte> out(header, std::byte{0});
    const auto mark = [&](usize pos, usize value) {
        const auto word = static_cast<u16>(value / 4);
        out[pos] = static_cast<std::byte>(word);
        out[pos + 1] = static_cast<std::byte>(word >> 8u);
    };
    out[0] = static_cast<std::byte>(width);
    out[1] = static_cast<std::byte>(height);
    usize at = header + 4 * count;
    out.resize(at, std::byte{0});
    mark(20, at);
    at += align4(count);
    out.resize(at, std::byte{0});
    mark(2, at);
    at += align4(2 * count);
    out.resize(at, std::byte{0});
    for (usize i = 0; i < 4; ++i) {
        mark(4 + 4 * i, at);
        mark(6 + 4 * i, at);
    }
    const auto section = [&](usize pos) {
        mark(pos, at);
        at += 4;
        out.resize(at, std::byte{0});
    };
    section(32);
    section(34);
    section(40);
    section(36);
    mark(42, at);
    return out;
}

inline std::vector<std::byte> make_field_scenes() {
    std::vector<std::byte> scenes(4 + 3 * 8, std::byte{0});
    put_le32(scenes, 0, 3);
    put_le16(scenes, 4, 1);
    scenes[4 + 7] = std::byte{5};
    put_le16(scenes, 12, 2);
    scenes[12 + 7] = std::byte{5};
    put_le16(scenes, 20, 3);
    scenes[20 + 7] = std::byte{9};
    return scenes;
}

inline std::vector<std::byte> make_field_module(u32 area = kAreaIndex) {
    std::vector<std::byte> module(kModuleBytes, std::byte{0});
    put_le32(module, 0, 52u + area);
    put_le32(module, kModuleOffsetLoad, kProgram + kModuleOffsetSetup);
    put_bytes(module, kModuleOffsetSetup, {0xF0, 0x02, 0x03});
    put_bytes(module, kActorOffset,
              {0x02, 0x00, 0x01, 0xAA, 0xBB, 0xCC, 0x00, 0x01, 0x01, 0x02, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6});
    put_bytes(module, kPropOffset, {0xE0, 0x22, 0x00, 0x02, 0x00, 0x03, 0x33});
    put_bytes(module, kNpcOffset,
              {0x60, 0x11, 0x12, 0x13, 0x01, 0x03, 0x00, 0x04, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7});
    module[kTerminatorOffset] = std::byte{0xFF};
    return module;
}

inline std::vector<std::byte> make_field_executable(u32 area = kAreaIndex) {
    std::vector<std::byte> executable(4096, std::byte{0});
    put_bytes(executable, 0, {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'});
    put_le32(executable, 0x18, kExeBase);
    put_le32(executable, field_table_offset(area), kProgram + kModuleOffsetLoad);
    return executable;
}

struct AreaFixture {
    u32 area = kAreaIndex;
    u8 width = 8;
    u8 height = 6;
    std::vector<std::byte> map;
    std::vector<std::byte> cells;
    std::vector<std::byte> scenes;
    std::vector<std::byte> module;
    std::vector<std::byte> executable;
    std::vector<std::byte> archive;

    [[nodiscard]] FieldPlacement placement() const {
        return {area, width, height, std::span<const std::byte>(scenes), std::span<const std::byte>(executable)};
    }
};

inline std::vector<std::byte> make_field_archive(const AreaFixture& fixture) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(emi_sector_size - emi_header_size - 4 * emi_toc_entry_size, std::byte{0xd7});
    archive.trailing_padding.assign(emi_sector_size, std::byte{0xa5});
    const auto append = [&](const std::vector<std::byte>& payload, u32 address, std::byte fill_byte, u16 unknown) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.file_type = 0;
        entry.first_word = first_word(payload);
        entry.table_unknown = unknown;
        entry.payload = payload;
        const usize aligned = (payload.size() + emi_sector_size - 1) & ~(emi_sector_size - 1);
        entry.padding.assign(aligned - payload.size(), fill_byte);
        archive.entries.push_back(std::move(entry));
    };
    append(fixture.map, usa_addresses.map, std::byte{0x31}, 0xa100);
    append(fixture.cells, usa_addresses.cells, std::byte{0x32}, 0xa101);
    append(fixture.scenes, usa_addresses.actors, std::byte{0x33}, 0xa102);
    append(fixture.module, usa_addresses.modules[6], std::byte{0x34}, 0xa103);
    return encode_emi(archive);
}

inline AreaFixture make_area_fixture(u32 area = kAreaIndex) {
    AreaFixture fixture;
    fixture.area = area;
    fixture.map = make_field_map(fixture.width, fixture.height);
    fixture.cells = fill(5000, std::byte{0x12});
    fixture.scenes = make_field_scenes();
    fixture.module = make_field_module(area);
    fixture.executable = make_field_executable(area);
    fixture.archive = make_field_archive(fixture);
    return fixture;
}

inline constexpr usize kExitTableStart = 4;
inline constexpr usize kExitRowBytes = 12;
inline constexpr usize kExitRowCount = 4;

inline void put_field_exit_row(std::vector<std::byte>& module, usize index, std::initializer_list<u8> row) {
    put_bytes(module, kExitTableStart + index * kExitRowBytes, row);
}

// Adds four valid direct exits before the setup stream and points the area load record at them.
inline void attach_field_exits(AreaFixture& fixture) {
    auto& module = fixture.module;
    put_le32(module, kModuleOffsetLoad + 0x20, kProgram + kExitTableStart);
    module[kModuleOffsetLoad + 0x30] = static_cast<std::byte>(kExitRowCount - 1);
    put_field_exit_row(module, 0, {0, 0, 10, 0, 0x00, 0x02, 0x00, 0x03, 0, 1, 1, 0});
    put_field_exit_row(module, 1, {1, 0, 2, 0, 0x00, 0x01, 0x00, 0x01, 0, 1, 2, 0});
    put_field_exit_row(module, 2, {2, 1, 33, 0, 0, 0, 0, 0, 1, 2, 3, 0});
    put_field_exit_row(module, 3, {3, 0, 45, 0, 0x00, 0x03, 0x00, 0x02, 0, 1, 4, 0});
    fixture.archive = make_field_archive(fixture);
}

inline constexpr usize kAreaAnimationSlot = 4;

// One section and one two-frame clip: two show steps, one jump step, and two padding bytes.
inline std::vector<std::byte> make_field_animation_script() {
    return {
        std::byte{4},    std::byte{0},    std::byte{0},    std::byte{0},    std::byte{2},    std::byte{0},
        std::byte{2},    std::byte{3},    std::byte{3},    std::byte{0},    std::byte{4},    std::byte{1},
        std::byte{0x80}, std::byte{1},    std::byte{4},    std::byte{0},    std::byte{10},   std::byte{0},
        std::byte{1},    std::byte{0x05}, std::byte{0xf8}, std::byte{0xf0}, std::byte{0x10}, std::byte{0x20},
        std::byte{1},    std::byte{0x05}, std::byte{0xf8}, std::byte{0xf0}, std::byte{0x10}, std::byte{0x21},
        std::byte{0x55}, std::byte{0xaa},
    };
}

// Appends the canonical area script slot to a fixture archive.
inline void attach_field_animation(AreaFixture& fixture) {
    auto archive = parse_emi(fixture.archive);
    const auto payload = make_field_animation_script();
    EmiEntry entry;
    entry.ram_ptr = usa_addresses.area_script;
    entry.file_type = 0;
    entry.first_word = first_word(payload);
    entry.table_unknown = 0xa104;
    entry.payload = payload;
    const usize aligned = (payload.size() + emi_sector_size - 1) & ~(emi_sector_size - 1);
    entry.padding.assign(aligned - payload.size(), std::byte{0x55});
    archive.entries.push_back(std::move(entry));
    fixture.archive = encode_emi(archive);
}

inline AreaFixture make_empty_grid_fixture(usize width = 8, usize height = 6) {
    AreaFixture fixture = make_area_fixture();
    fixture.width = static_cast<u8>(width);
    fixture.height = static_cast<u8>(height);
    fixture.map = make_field_map(width, height);
    fixture.cells = fill(5000, std::byte{0x00});
    fixture.archive = make_field_archive(fixture);
    return fixture;
}

inline DiscFixture make_area_disc(const AreaFixture& fixture) {
    DiscFixture disc;
    disc.archives.emplace(std::string(kAreaArchive), fixture.archive);
    disc.archives.emplace(std::string(kPinnedExe), fixture.executable);
    return disc;
}

inline DiscFixture area_disc_with_archive(const AreaFixture& fixture, std::vector<std::byte> archive) {
    DiscFixture disc;
    disc.archives.emplace(std::string(kAreaArchive), std::move(archive));
    disc.archives.emplace(std::string(kPinnedExe), fixture.executable);
    return disc;
}

} // namespace bof3::legacy::test_fixture
