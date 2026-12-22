#pragma once

#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/types.hpp>

#include "../../src/field_placement.hpp"

#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>

namespace bof3::importer::test_fixture {

using namespace bof3;
using namespace bof3::retail;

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
inline constexpr usize kExitTableStart = 4;
inline constexpr usize kExitRowBytes = 12;
inline constexpr usize kExitRowCount = 4;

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

inline void put_field_exit_row(std::vector<std::byte>& module, usize index, std::initializer_list<u8> row) {
    put_bytes(module, kExitTableStart + index * kExitRowBytes, row);
}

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

} // namespace bof3::importer::test_fixture
