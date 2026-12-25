#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/field_placement.hpp>
#include <bof3/assets/schema/types.hpp>

#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>

namespace bof3::assets::import::test_fixture {

using ::bof3::assets::formats::EmiArchive;
using ::bof3::assets::formats::EmiEntry;
using ::bof3::assets::formats::EncodeEmi;
using ::bof3::assets::formats::kEmiHeaderSize;
using ::bof3::assets::formats::kEmiSectorSize;
using ::bof3::assets::formats::kEmiTocEntrySize;
using ::bof3::assets::formats::kUsaAddresses;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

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

inline std::vector<std::byte> Fill(usize size, std::byte value) {
    return std::vector<std::byte>(size, value);
}

inline u32 FirstWord(std::span<const std::byte> payload) {
    u32 word = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) {
        word |= std::to_integer<u32>(payload[i]) << (i * 8);
    }
    return word;
}

inline usize FieldTableOffset(u32 area, u32 base = kExeBase) noexcept {
    return kSectorSize + static_cast<usize>(kAreaLoads - base) + static_cast<usize>(area) * sizeof(u32);
}

inline void PutLe16(std::vector<std::byte>& out, usize at, u16 value) {
    out[at] = static_cast<std::byte>(value);
    out[at + 1] = static_cast<std::byte>(value >> 8u);
}

inline void PutLe32(std::vector<std::byte>& out, usize at, u32 value) {
    for (usize i = 0; i < 4; ++i) out[at + i] = static_cast<std::byte>(value >> (i * 8u));
}

inline void PutBe16(std::vector<std::byte>& out, usize at, u16 value) {
    out[at] = static_cast<std::byte>(value >> 8u);
    out[at + 1] = static_cast<std::byte>(value);
}

inline void PutBytes(std::vector<std::byte>& out, usize at, std::initializer_list<u8> values) {
    for (const auto value : values) out[at++] = static_cast<std::byte>(value);
}

inline std::vector<std::byte> MakeFieldMap(usize width, usize height) {
    constexpr usize kHeader = 48;
    const usize count = width * height;
    const auto align4 = [](usize value) { return (value + 3) & ~usize{3}; };
    std::vector<std::byte> out(kHeader, std::byte{0});
    const auto mark = [&](usize pos, usize value) {
        const auto word = static_cast<u16>(value / 4);
        out[pos] = static_cast<std::byte>(word);
        out[pos + 1] = static_cast<std::byte>(word >> 8u);
    };
    out[0] = static_cast<std::byte>(width);
    out[1] = static_cast<std::byte>(height);
    usize at = kHeader + 4 * count;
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

inline std::vector<std::byte> MakeFieldScenes() {
    std::vector<std::byte> scenes(4 + 3 * 8, std::byte{0});
    PutLe32(scenes, 0, 3);
    PutLe16(scenes, 4, 1);
    scenes[4 + 7] = std::byte{5};
    PutLe16(scenes, 12, 2);
    scenes[12 + 7] = std::byte{5};
    PutLe16(scenes, 20, 3);
    scenes[20 + 7] = std::byte{9};
    return scenes;
}

inline std::vector<std::byte> MakeFieldModule(u32 area = kAreaIndex) {
    std::vector<std::byte> module(kModuleBytes, std::byte{0});
    PutLe32(module, 0, 52u + area);
    PutLe32(module, kModuleOffsetLoad, kProgram + kModuleOffsetSetup);
    PutBytes(module, kModuleOffsetSetup, {0xF0, 0x02, 0x03});
    PutBytes(module, kActorOffset,
             {0x02, 0x00, 0x01, 0xAA, 0xBB, 0xCC, 0x00, 0x01, 0x01, 0x02, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6});
    PutBytes(module, kPropOffset, {0xE0, 0x22, 0x00, 0x02, 0x00, 0x03, 0x33});
    PutBytes(module, kNpcOffset,
             {0x60, 0x11, 0x12, 0x13, 0x01, 0x03, 0x00, 0x04, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7});
    module[kTerminatorOffset] = std::byte{0xFF};
    return module;
}

inline std::vector<std::byte> MakeFieldExecutable(u32 area = kAreaIndex) {
    std::vector<std::byte> executable(4096, std::byte{0});
    PutBytes(executable, 0, {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'});
    PutLe32(executable, 0x18, kExeBase);
    PutLe32(executable, FieldTableOffset(area), kProgram + kModuleOffsetLoad);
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

    [[nodiscard]] FieldPlacement Placement() const {
        return {area, width, height, std::span<const std::byte>(scenes), std::span<const std::byte>(executable)};
    }
};

inline std::vector<std::byte> MakeFieldArchive(const AreaFixture& fixture) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 4 * kEmiTocEntrySize, std::byte{0xd7});
    archive.trailing_padding.assign(kEmiSectorSize, std::byte{0xa5});
    const auto append = [&](const std::vector<std::byte>& payload, u32 address, std::byte fill_byte, u16 unknown) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.file_type = 0;
        entry.first_word = FirstWord(payload);
        entry.table_unknown = unknown;
        entry.payload = payload;
        const usize aligned = (payload.size() + kEmiSectorSize - 1) & ~(kEmiSectorSize - 1);
        entry.padding.assign(aligned - payload.size(), fill_byte);
        archive.entries.push_back(std::move(entry));
    };
    append(fixture.map, kUsaAddresses.map, std::byte{0x31}, 0xa100);
    append(fixture.cells, kUsaAddresses.cells, std::byte{0x32}, 0xa101);
    append(fixture.scenes, kUsaAddresses.actors, std::byte{0x33}, 0xa102);
    append(fixture.module, kUsaAddresses.modules[6], std::byte{0x34}, 0xa103);
    return EncodeEmi(archive);
}

inline AreaFixture MakeAreaFixture(u32 area = kAreaIndex) {
    AreaFixture fixture;
    fixture.area = area;
    fixture.map = MakeFieldMap(fixture.width, fixture.height);
    fixture.cells = Fill(5000, std::byte{0x12});
    fixture.scenes = MakeFieldScenes();
    fixture.module = MakeFieldModule(area);
    fixture.executable = MakeFieldExecutable(area);
    fixture.archive = MakeFieldArchive(fixture);
    return fixture;
}

inline void PutFieldExitRow(std::vector<std::byte>& module, usize index, std::initializer_list<u8> row) {
    PutBytes(module, kExitTableStart + index * kExitRowBytes, row);
}

inline void AttachFieldExits(AreaFixture& fixture) {
    auto& module = fixture.module;
    PutLe32(module, kModuleOffsetLoad + 0x20, kProgram + kExitTableStart);
    module[kModuleOffsetLoad + 0x30] = static_cast<std::byte>(kExitRowCount - 1);
    PutFieldExitRow(module, 0, {0, 0, 10, 0, 0x00, 0x02, 0x00, 0x03, 0, 1, 1, 0});
    PutFieldExitRow(module, 1, {1, 0, 2, 0, 0x00, 0x01, 0x00, 0x01, 0, 1, 2, 0});
    PutFieldExitRow(module, 2, {2, 1, 33, 0, 0, 0, 0, 0, 1, 2, 3, 0});
    PutFieldExitRow(module, 3, {3, 0, 45, 0, 0x00, 0x03, 0x00, 0x02, 0, 1, 4, 0});
    fixture.archive = MakeFieldArchive(fixture);
}

} // namespace bof3::assets::import::test_fixture
