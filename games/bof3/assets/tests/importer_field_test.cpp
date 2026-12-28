#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/import/catalog_source.hpp>
#include <bof3/assets/import/disc_source.hpp>
#include <bof3/assets/import/field_animation.hpp>
#include <bof3/assets/import/field_exits.hpp>
#include <bof3/assets/import/field_grid.hpp>
#include <bof3/assets/import/field_map_patch.hpp>
#include <bof3/assets/import/field_placement.hpp>
#include <bof3/assets/import/field_routes.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/import/virtual_emi.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/vfs/mount.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::assets::import;
using namespace bof3::assets::formats;
using core::AppendLe;
using core::LoadLe;
using core::ReadLe;
using core::StoreLe;
using Bytes = std::vector<byte>;
using Grid = std::array<byte, 5000>;
using Step = std::pair<u8, u8>;

constexpr u32 kAreaIndex = 1;
constexpr u32 kAreas = 200;
constexpr u32 kFirstAreaModule = 52;
constexpr u32 kProgram = kUsaAddresses.modules[6];
constexpr u32 kAreaLoads = 0x8017F974u;
constexpr u32 kExeBase = 0x8017F800u;
constexpr usize kSectorSize = 2048u;
constexpr usize kModuleOffsetSetup = 0x40;
constexpr usize kModuleOffsetLoad = 0x100;
constexpr usize kModuleBytes = 0x200;
constexpr usize kActorOffset = kModuleOffsetSetup + 3;
constexpr usize kPropOffset = kActorOffset + 17;
constexpr usize kNpcOffset = kPropOffset + 7;
constexpr usize kTerminatorOffset = kNpcOffset + 16;
constexpr usize kExitRow = 12;
constexpr usize kExitTableStart = 4;
constexpr usize kExitRowCount = 4;
constexpr usize kTablePointer = 0x20;
constexpr usize kTableCount = 0x30;
constexpr usize kMapHeaderBytes = 48;

constexpr std::array<u8, 12> kDirectA = {0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0};
constexpr std::array<u8, 12> kDirectB = {1, 0, 1, 0, 128, 1, 0, 2, 1, 2, 5, 0};
constexpr std::array<u8, 12> kConditional = {0, 1, 255, 255, 0, 0, 0, 0, 0, 1, 0, 0};

usize Align4(usize value) noexcept {
    return (value + 3u) & ~usize{3u};
}

usize RowAt(usize index) noexcept {
    return 4 + index * kExitRow;
}

u8 Octet(std::span<const byte> data, usize at) noexcept {
    return std::to_integer<u8>(data[at]);
}

byte Flipped(byte value) noexcept {
    return static_cast<byte>(std::to_integer<u8>(value) ^ 0x01u);
}

void PutBe16(Bytes& out, usize at, u16 value) {
    out[at] = static_cast<byte>(value >> 8u);
    out[at + 1] = static_cast<byte>(value);
}

void PutLe16At(Bytes& out, usize at, u16 value) {
    StoreLe<u16>(out.data() + at, value);
}

void PutLe32At(Bytes& out, usize at, u32 value) {
    StoreLe<u32>(out.data() + at, value);
}

void PutBytes(Bytes& out, usize at, std::span<const u8> values) {
    if (at + values.size() > out.size()) return;
    for (const auto value : values) out[at++] = static_cast<byte>(value);
}

void PutBytes(Bytes& out, usize at, std::initializer_list<u8> values) {
    PutBytes(out, at, std::span<const u8>{values.begin(), values.size()});
}

void PutRow(Bytes& out, usize at, const std::array<u8, 12>& row) {
    for (usize i = 0; i < row.size(); ++i) out[at + i] = static_cast<byte>(row[i]);
}

u32 FirstWord(std::span<const byte> payload) {
    u32 word = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) word |= std::to_integer<u32>(payload[i]) << (i * 8);
    return word;
}

usize FieldTableOffset(u32 area, u32 base = kExeBase) noexcept {
    return kSectorSize + static_cast<usize>(kAreaLoads - base) + static_cast<usize>(area) * sizeof(u32);
}

Grid FilledGrid(byte value) {
    Grid grid{};
    grid.fill(value);
    return grid;
}

// --- Shared AreaFixture (replaces fixtures/area_fixture.hpp) ---

Bytes MakeFieldMap(usize width, usize height) {
    const usize count = width * height;
    Bytes out(kMapHeaderBytes, byte{0});
    const auto mark = [&](usize pos, usize value) { PutLe16At(out, pos, static_cast<u16>(value / 4)); };
    out[0] = static_cast<byte>(width);
    out[1] = static_cast<byte>(height);
    usize at = kMapHeaderBytes + 4 * count;
    out.resize(at, byte{0});
    mark(20, at);
    at += Align4(count);
    out.resize(at, byte{0});
    mark(2, at);
    at += Align4(2 * count);
    out.resize(at, byte{0});
    for (usize i = 0; i < 4; ++i) {
        mark(4 + 4 * i, at);
        mark(6 + 4 * i, at);
    }
    for (usize pos : {32u, 34u, 40u, 36u}) {
        mark(pos, at);
        at += 4;
        out.resize(at, byte{0});
    }
    mark(42, at);
    return out;
}

Bytes MakeFieldScenes() {
    Bytes scenes(4 + 3 * 8, byte{0});
    PutLe32At(scenes, 0, 3);
    PutLe16At(scenes, 4, 1);
    scenes[11] = byte{5};
    PutLe16At(scenes, 12, 2);
    scenes[19] = byte{5};
    PutLe16At(scenes, 20, 3);
    scenes[27] = byte{9};
    return scenes;
}

Bytes MakeFieldModule(u32 area = kAreaIndex) {
    Bytes module(kModuleBytes, byte{0});
    PutLe32At(module, 0, kFirstAreaModule + area);
    PutLe32At(module, kModuleOffsetLoad, kProgram + kModuleOffsetSetup);
    PutBytes(module, kModuleOffsetSetup, {0xF0, 0x02, 0x03});
    PutBytes(module, kActorOffset,
             {0x02, 0x00, 0x01, 0xAA, 0xBB, 0xCC, 0x00, 0x01, 0x01, 0x02, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6});
    PutBytes(module, kPropOffset, {0xE0, 0x22, 0x00, 0x02, 0x00, 0x03, 0x33});
    PutBytes(module, kNpcOffset,
             {0x60, 0x11, 0x12, 0x13, 0x01, 0x03, 0x00, 0x04, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7});
    module[kTerminatorOffset] = byte{0xFF};
    return module;
}

Bytes MakeFieldExecutable(u32 area = kAreaIndex) {
    Bytes executable(4096, byte{0});
    PutBytes(executable, 0, {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'});
    PutLe32At(executable, 0x18, kExeBase);
    PutLe32At(executable, FieldTableOffset(area), kProgram + kModuleOffsetLoad);
    return executable;
}

struct AreaFixture {
    u32 area = kAreaIndex;
    u8 width = 8;
    u8 height = 6;
    Bytes map, cells, scenes, module, executable, archive;

    [[nodiscard]] FieldPlacement Placement() const {
        return {area, width, height, std::span<const byte>(scenes), std::span<const byte>(executable)};
    }
};

Bytes MakeFieldArchive(const AreaFixture& fixture) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    archive.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 4 * kEmiTocEntrySize, byte{0xd7});
    archive.trailing_padding.assign(kEmiSectorSize, byte{0xa5});
    const auto append = [&](const Bytes& payload, u32 address, byte fill_byte, u16 unknown) {
        const usize aligned = (payload.size() + kEmiSectorSize - 1) & ~(kEmiSectorSize - 1);
        EmiEntry entry{0, 0, address, FirstWord(payload), 0, unknown, payload, {}};
        entry.padding.assign(aligned - payload.size(), fill_byte);
        archive.entries.push_back(std::move(entry));
    };
    append(fixture.map, kUsaAddresses.map, byte{0x31}, 0xa100);
    append(fixture.cells, kUsaAddresses.cells, byte{0x32}, 0xa101);
    append(fixture.scenes, kUsaAddresses.actors, byte{0x33}, 0xa102);
    append(fixture.module, kUsaAddresses.modules[6], byte{0x34}, 0xa103);
    return EncodeEmi(archive);
}

AreaFixture MakeAreaFixture(u32 area = kAreaIndex) {
    AreaFixture f;
    f.area = area;
    f.map = MakeFieldMap(f.width, f.height);
    f.cells.assign(5000, byte{0x12});
    f.scenes = MakeFieldScenes();
    f.module = MakeFieldModule(area);
    f.executable = MakeFieldExecutable(area);
    f.archive = MakeFieldArchive(f);
    return f;
}

void AttachFieldExits(AreaFixture& f) {
    PutLe32At(f.module, kModuleOffsetLoad + kTablePointer, kProgram + kExitTableStart);
    f.module[kModuleOffsetLoad + kTableCount] = static_cast<byte>(kExitRowCount - 1);
    const std::array<std::array<u8, 12>, 4> rows = {{
        {0, 0, 10, 0, 0x00, 0x02, 0x00, 0x03, 0, 1, 1, 0},
        {1, 0, 2, 0, 0x00, 0x01, 0x00, 0x01, 0, 1, 2, 0},
        {2, 1, 33, 0, 0, 0, 0, 0, 1, 2, 3, 0},
        {3, 0, 45, 0, 0x00, 0x03, 0x00, 0x02, 0, 1, 4, 0},
    }};
    for (usize i = 0; i < rows.size(); ++i) PutRow(f.module, kExitTableStart + i * kExitRow, rows[i]);
    f.archive = MakeFieldArchive(f);
}

bool ApplyPlacement(const AreaFixture& fixture, Bytes& original, const Bytes& candidate) {
    return ApplyFieldPlacement(fixture.Placement(), std::span<byte>(original), std::span<const byte>(candidate));
}

struct ActorShape {
    u8 size;
    u8 position;
    bool scene;
    bool facing;
};

void WriteActorShape(Bytes& module, usize type, const ActorShape& shape, usize at) {
    const auto size = static_cast<usize>(shape.size);
    const auto pos = static_cast<usize>(shape.position);
    module[at] = static_cast<byte>((type << 4u) | 2u);
    if (pos != 0) {
        if (shape.scene) PutBe16(module, at + 1, 1);
        PutBytes(module, at + pos, {0x00, 0x01, 0x00, 0x01});
    }
    for (usize i = 1; i < size; ++i) {
        const bool editable = pos != 0 && i >= pos && i < pos + 4;
        const bool scene = shape.scene && (i == 1 || i == 2);
        if (!editable && !scene) module[at + i] = static_cast<byte>(0x40u + static_cast<u32>(type + i));
    }
}

void CheckActorShape(const FieldPlacement& field, const Bytes& module, usize type, const ActorShape& shape,
                     usize base) {
    const auto pos = static_cast<usize>(shape.position);
    auto candidate = module;
    if (pos != 0) {
        if (shape.facing) candidate[base] = static_cast<byte>((type << 4u) | 3u);
        if (shape.scene) PutBe16(candidate, base + 1, 2);
        PutBytes(candidate, base + pos, {0x01, 0x02, 0x00, 0x03});
    }
    auto applied = module;
    CHECK(ApplyFieldPlacement(field, applied, candidate));
    CHECK(applied == candidate);

    auto rejected = module;
    auto damaged = candidate;
    damaged[base + static_cast<usize>(shape.size) - 1] ^= byte{1};
    CHECK_FALSE(ApplyFieldPlacement(field, rejected, damaged));
    CHECK(rejected == module);

    if (pos == 0) {
        auto changed_op = module;
        changed_op[base] ^= byte{1};
        auto untouched = module;
        CHECK_FALSE(ApplyFieldPlacement(field, untouched, changed_op));
        CHECK(untouched == module);
    }
}

void CheckPlacementExeBounds(const AreaFixture& fixture) {
    const auto rejects = [&](const Bytes& module, const Bytes& executable = {}) {
        auto target = module;
        auto field = fixture.Placement();
        if (!executable.empty()) field.executable = executable;
        CHECK_FALSE(ApplyFieldPlacement(field, target, module));
        CHECK(target == module);
    };
    auto exe = fixture.executable;
    exe[0] ^= byte{1};
    rejects(fixture.module, exe);
    exe = fixture.executable;
    PutLe32At(exe, 0x18, kAreaLoads + 1);
    rejects(fixture.module, exe);
    exe = fixture.executable;
    PutLe32At(exe, FieldTableOffset(fixture.area), kProgram + kModuleBytes);
    rejects(fixture.module, exe);
    exe = fixture.executable;
    exe.resize(1024);
    rejects(fixture.module, exe);
    exe = fixture.executable;
    exe.resize(kSectorSize);
    rejects(fixture.module, exe);
    exe = fixture.executable;
    PutLe32At(exe, FieldTableOffset(fixture.area), kProgram + kModuleOffsetLoad + 1);
    auto bad = fixture.module;
    PutLe32At(bad, kModuleOffsetLoad + 1, kProgram + kModuleOffsetSetup);
    rejects(bad, exe);

    auto base_exe = fixture.executable;
    PutLe32At(base_exe, 0x18, kAreaLoads);
    PutLe32At(base_exe, FieldTableOffset(fixture.area, kAreaLoads), kProgram + kModuleOffsetLoad);
    auto field = fixture.Placement();
    field.executable = base_exe;
    auto target = fixture.module;
    CHECK(ApplyFieldPlacement(field, target, fixture.module));

    auto area_exe = fixture.executable;
    PutLe32At(area_exe, 0x18, kAreaLoads);
    PutLe32At(area_exe, FieldTableOffset(199, kAreaLoads), kProgram + kModuleOffsetLoad);
    auto area_module = fixture.module;
    PutLe32At(area_module, 0, kFirstAreaModule + 199);
    auto area_field = fixture.Placement();
    area_field.area = 199;
    area_field.executable = area_exe;
    auto area_target = area_module;
    CHECK(ApplyFieldPlacement(area_field, area_target, area_module));
    area_field.executable = fixture.executable;
    CHECK_FALSE(ApplyFieldPlacement(area_field, area_target, area_module));
    CHECK(area_target == area_module);
}

void CheckPlacementScenesAndDims(const AreaFixture& fixture) {
    const auto rejects_scenes = [&](const Bytes& table) {
        auto copy = fixture.module;
        const FieldPlacement field{3, 8, 6, table, fixture.executable};
        CHECK_FALSE(ApplyFieldPlacement(field, copy, fixture.module));
        CHECK(copy == fixture.module);
    };
    auto short_scenes = fixture.scenes;
    short_scenes.resize(short_scenes.size() - 8);
    rejects_scenes(short_scenes);
    rejects_scenes(Bytes{});
    auto bad_scenes = fixture.scenes;
    PutLe32At(bad_scenes, 0, 4);
    rejects_scenes(bad_scenes);
    bad_scenes = fixture.scenes;
    bad_scenes.resize(4 + 2 * 8);
    rejects_scenes(bad_scenes);
    Bytes too_many(4 + 256 * 8);
    PutLe32At(too_many, 0, 256);
    rejects_scenes(too_many);

    Bytes empty_scenes(4);
    PutLe32At(empty_scenes, 0, 0);
    auto empty_target = fixture.module;
    CHECK(ApplyFieldPlacement({3, 8, 6, empty_scenes, fixture.executable}, empty_target, fixture.module));

    for (const auto& [w, h] : {std::pair<u8, u8>{0, 6}, std::pair<u8, u8>{8, 0}}) {
        auto zero = fixture.Placement();
        zero.width = w;
        zero.height = h;
        auto copy = fixture.module;
        CHECK_FALSE(ApplyFieldPlacement(zero, copy, fixture.module));
    }
    auto outside = fixture.Placement();
    outside.area = 200;
    auto copy = fixture.module;
    CHECK_FALSE(ApplyFieldPlacement(outside, copy, fixture.module));
}

// --- Field exits helpers ---

struct ExitFixture {
    Bytes module;
    usize setup = 0;
    usize load = 0;
    u8 width = 2;
    u8 height = 2;
};

ExitFixture MakeRows(std::initializer_list<std::array<u8, 12>> rows, usize padding = 8) {
    ExitFixture f;
    f.setup = Align4(4 + rows.size() * kExitRow + padding);
    f.load = f.setup + 16;
    f.module.assign(f.load + 52, byte{0});
    PutLe32At(f.module, 0, kFirstAreaModule);
    usize at = 4;
    for (const auto& row : rows) {
        PutRow(f.module, at, row);
        at += kExitRow;
    }
    PutLe32At(f.module, f.load, kProgram + static_cast<u32>(f.setup));
    PutLe32At(f.module, f.load + kTablePointer, kProgram + 4);
    f.module[f.load + kTableCount] = static_cast<byte>(rows.size() - 1);
    return f;
}

ExitFixture MakeExitFixture() {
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

bool ValidExit(const ExitFixture& f, const Bytes& candidate) {
    return ValidExitChanges(f.module, candidate, f.setup, f.load, f.width, f.height);
}

void CopyRow(const Bytes& original, Bytes& candidate, usize recipient, usize donor) {
    const auto to = RowAt(recipient);
    const auto from = RowAt(donor);
    for (usize i = 2; i < 8; ++i) candidate[to + i] = original[from + i];
    candidate[to + 10] = original[from + 10];
}

struct Target {
    u16 area, x2, y2;
    u8 facing;
    bool operator==(const Target&) const = default;
};

std::optional<usize> Pointer(std::span<const byte> data, usize at) noexcept {
    const auto word = ReadLe<u32>(data, at);
    if (!word || *word < kProgram) return std::nullopt;
    const auto off = static_cast<u64>(*word - kProgram);
    return off < data.size() ? std::optional{static_cast<usize>(off)} : std::nullopt;
}

std::optional<Target> DirectTarget(std::span<const byte> module, usize at, u32 source, u8 width, u8 height) noexcept {
    const auto x = Octet(module, at);
    const auto y = Octet(module, at + 1);
    const auto span = Octet(module, at + 9);
    const auto vertical = Octet(module, at + 8);
    if (x >= width || y >= height || span == 0 || vertical > 1) return std::nullopt;
    if (span > (vertical == 0 ? u32{width} - x : u32{height} - y)) return std::nullopt;
    if (((Octet(module, at + 4) | Octet(module, at + 6)) & 127u) != 0) return std::nullopt;
    const auto bytes = module.subspan(at + 2, 10);
    const Target target{LoadLe<u16>(bytes.data()), static_cast<u16>(LoadLe<u16>(bytes.data() + 2) >> 7u),
                        static_cast<u16>(LoadLe<u16>(bytes.data() + 4) >> 7u), Octet(bytes, 8)};
    if (target.area >= kAreas || (target.facing & 15u) >= 8u) return std::nullopt;
    if (target.area == source && ((target.x2 + 1u) / 2u >= width || (target.y2 + 1u) / 2u >= height))
        return std::nullopt;
    return target;
}

struct TableInfo {
    usize start = 0, rows = 0;
    std::vector<std::optional<Target>> originals;
    std::vector<bool> editable, conditional;
    std::vector<usize> choices;
};

TableInfo InspectTable(std::span<const byte> module, usize load, usize setup, u32 source, u8 width, u8 height) {
    TableInfo info;
    if (load + kTableCount >= module.size()) return info;
    const auto count = static_cast<usize>(Octet(module, load + kTableCount)) + 1;
    const auto start = Pointer(module, load + kTablePointer);
    if (!start || *start < 4 || *start % 4 != 0 || *start > setup || count * kExitRow > setup - *start) return info;
    info = {*start,
            count,
            std::vector<std::optional<Target>>(count),
            std::vector<bool>(count),
            std::vector<bool>(count),
            std::vector<usize>(count)};
    for (usize i = 0; i < count; ++i) {
        const auto at = info.start + i * kExitRow;
        if (LoadLe<u16>(module.data() + at + 2) == 0xFFFFu) {
            info.conditional[i] = true;
            const auto ptrs = Pointer(module, load + 0x24);
            const auto cnts = Pointer(module, load + 0x28);
            const auto idx = static_cast<usize>(LoadLe<u16>(module.data() + at + 4));
            if (ptrs && cnts && *cnts < module.size() && idx < module.size() - *cnts) {
                const auto c = static_cast<usize>(Octet(module, *cnts + idx)) + 1;
                if (const auto t = Pointer(module, *ptrs + idx * 4);
                    t && *t <= module.size() && c <= (module.size() - *t) / 10)
                    info.choices[i] = c;
            }
        } else {
            info.originals[i] = DirectTarget(module, at, source, width, height);
        }
    }
    std::optional<Target> first;
    bool alt = false;
    for (const auto& t : info.originals) {
        if (!t) continue;
        if (!first)
            first = *t;
        else if (!(*t == *first)) {
            alt = true;
            break;
        }
    }
    for (usize i = 0; i < count; ++i) info.editable[i] = alt && info.originals[i].has_value();
    return info;
}

std::optional<std::pair<usize, usize>> FindAreaLayout(std::span<const byte> module, std::span<const byte> exe,
                                                      u32 area) {
    constexpr std::array<u8, 8> kMagic = {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'};
    if (module.size() < 4 || exe.size() < kSectorSize) return std::nullopt;
    for (usize i = 0; i < kMagic.size(); ++i)
        if (Octet(exe, i) != kMagic[i]) return std::nullopt;
    const auto base = LoadLe<u32>(exe.data() + 0x18);
    if (base > kAreaLoads) return std::nullopt;
    const auto off = static_cast<u64>(kSectorSize) + (kAreaLoads - base) + u64{area} * 4;
    if (off % 4 != 0 || off + 4 > exe.size()) return std::nullopt;
    const auto load_addr = LoadLe<u32>(exe.data() + static_cast<usize>(off));
    if (load_addr < kProgram || load_addr - kProgram + 4 > module.size()) return std::nullopt;
    const usize load = load_addr - kProgram;
    if (load % 4 != 0 || LoadLe<u32>(module.data()) != kFirstAreaModule + area) return std::nullopt;
    const auto setup_addr = LoadLe<u32>(module.data() + load);
    if (setup_addr < kProgram) return std::nullopt;
    const usize setup = setup_addr - kProgram;
    if (setup < 4 || setup >= load || setup % 4 != 0) return std::nullopt;
    return std::pair{setup, load};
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

void CheckRetailAreaExits(const DiscSource& disc, std::span<const byte> exe, const std::string& path, u32 area,
                          usize& rows_total, usize& cond_total, usize& choices_total, usize& edit_total) {
    const auto raw = disc.ReadFile(path);
    REQUIRE(raw.has_value());
    const auto archive = ParseEmi(*raw);
    const auto* mod_entry = UniqueEntry(archive, kProgram);
    const auto* map_entry = UniqueEntry(archive, kUsaAddresses.map);
    REQUIRE((mod_entry && map_entry));
    const auto module = std::span<const byte>(mod_entry->payload);
    const auto map = ParseArea(map_entry->payload);
    const auto w = map.Layout().width;
    const auto h = map.Layout().height;
    const auto layout = FindAreaLayout(module, exe, area);
    REQUIRE(layout.has_value());
    REQUIRE(ValidExitChanges(module, module, layout->first, layout->second, w, h));

    const auto table = InspectTable(module, layout->second, layout->first, area, w, h);
    rows_total += table.rows;
    for (usize i = 0; i < table.rows; ++i) {
        const auto at = table.start + i * kExitRow;
        if (table.conditional[i]) {
            ++cond_total;
            choices_total += table.choices[i];
        }
        if (table.editable[i]) ++edit_total;
        auto bad = Bytes(module.begin(), module.end());
        bad[at + 11] ^= byte{1};
        CHECK_MESSAGE(!ValidExitChanges(module, bad, layout->first, layout->second, w, h),
                      "area " << area << " row " << i << " padding");
        if (!table.editable[i]) continue;
        const auto target = *table.originals[i];
        usize donor = table.rows;
        for (usize j = 0; j < table.rows; ++j)
            if (table.originals[j] && !(*table.originals[j] == target)) {
                donor = j;
                break;
            }
        REQUIRE(donor < table.rows);
        auto edited = Bytes(module.begin(), module.end());
        for (usize k = 2; k < 8; ++k) edited[at + k] = module[table.start + donor * kExitRow + k];
        edited[at + 10] = module[table.start + donor * kExitRow + 10];
        CHECK_MESSAGE(ValidExitChanges(module, edited, layout->first, layout->second, w, h),
                      "area " << area << " row " << i << " copy");
    }
}

// --- Field map patch helpers ---

struct MapFixtureInput {
    u8 width = 3;
    u8 height = 1;
    std::array<u8, 4> rect_counts{2, 1, 0, 0};
    std::array<u8, 4> quad_counts{1, 2, 0, 0};
    std::vector<u32> descriptors{0x00000000u, 0x00000010u, 0x00000100u, 0x00000101u,
                                 0x00000800u, 0x10000100u, 0x10000801u, 0x00ab0101u};
    std::vector<u8> codes;
    std::vector<u16> grid;
    bool heights = true;
};

struct MapPatchFixture {
    Bytes bytes;
    usize corners = 0, codes = 0, code_padding = 0, grid = 0, grid_padding = 0, descriptors = 0;
    std::array<usize, 4> rects{}, quads{};
    usize list_a = 0, list_b = 0, objects = 0, cells = 0, heights = 0;
};

void WriteMapPatchSections(MapPatchFixture& f, const MapFixtureInput& in, usize cell_count) {
    f.descriptors = f.bytes.size();
    for (u32 word : in.descriptors) AppendLe(f.bytes, word);
    for (usize bank = 0; bank < 4; ++bank) {
        f.rects[bank] = f.bytes.size();
        for (usize i = 0; i < usize{in.rect_counts[bank]} * 4; ++i) f.bytes.push_back(static_cast<byte>(0x20u + i));
        f.quads[bank] = f.bytes.size();
        for (usize i = 0; i < usize{in.quad_counts[bank]} * 8; ++i) f.bytes.push_back(static_cast<byte>(0x60u + i));
    }
    f.list_a = f.bytes.size();
    AppendLe<u16>(f.bytes, 0x2211u);
    f.bytes.insert(f.bytes.end(), {byte{0x01}, byte{0x33}});
    AppendLe<u32>(f.bytes, 0u);
    f.list_b = f.bytes.size();
    AppendLe<u16>(f.bytes, 0x5544u);
    f.bytes.insert(f.bytes.end(), {byte{0x02}, byte{0x66}});
    AppendLe<u32>(f.bytes, 0x12345678u);
    AppendLe<u32>(f.bytes, 0u);
    f.objects = f.bytes.size();
    AppendLe<u16>(f.bytes, 0x1234u);
    AppendLe<u16>(f.bytes, 1u);
    AppendLe<u32>(f.bytes, 0xcafebabeu);
    AppendLe<u32>(f.bytes, 0u);
    f.cells = f.bytes.size();
    f.bytes.insert(f.bytes.end(), {byte{1}, byte{2}});
    AppendLe<u16>(f.bytes, 2u);
    AppendLe<u16>(f.bytes, 0x8877u);
    f.bytes.insert(f.bytes.end(), {byte{0x01}, byte{0x99}});
    AppendLe<u32>(f.bytes, 0u);
    f.heights = f.bytes.size();
    if (in.heights)
        for (usize cell = 0; cell < cell_count; ++cell) f.bytes.push_back(static_cast<byte>(0x11u + cell));
}

MapPatchFixture MakeMapPatchFixture(const MapFixtureInput& in = {}) {
    const usize cell_count = usize{in.width} * in.height;
    MapPatchFixture f;
    f.corners = kMapHeaderBytes;
    f.codes = f.corners + 4 * cell_count;
    f.code_padding = f.codes + cell_count;
    const usize codes_padded = f.codes + Align4(cell_count);
    f.grid = codes_padded;
    f.grid_padding = f.grid + 2 * cell_count;
    const usize grid_padded = f.grid + Align4(2 * cell_count);

    f.bytes.assign(grid_padded, byte{});
    for (usize c = 0; c < cell_count; ++c) {
        f.bytes[f.codes + c] = static_cast<byte>(in.codes.empty() ? u8{0x20} : in.codes[c]);
        PutLe16At(f.bytes, f.grid + 2 * c, in.grid.empty() ? u16{0} : in.grid[c]);
    }
    std::fill(f.bytes.begin() + static_cast<isize>(f.code_padding), f.bytes.begin() + static_cast<isize>(codes_padded),
              byte{0xe5});
    std::fill(f.bytes.begin() + static_cast<isize>(f.grid_padding), f.bytes.begin() + static_cast<isize>(grid_padded),
              byte{0xd5});
    WriteMapPatchSections(f, in, cell_count);

    f.bytes[0] = static_cast<byte>(in.width);
    f.bytes[1] = static_cast<byte>(in.height);
    PutLe16At(f.bytes, 2, static_cast<u16>(f.grid / 4));
    for (usize b = 0; b < 4; ++b) {
        PutLe16At(f.bytes, 4 + 4 * b, static_cast<u16>(f.rects[b] / 4));
        PutLe16At(f.bytes, 6 + 4 * b, static_cast<u16>(f.quads[b] / 4));
    }
    constexpr std::array<std::pair<usize, u16>, 8> kFixed = {{{22, 0x0111},
                                                              {24, 0x0222},
                                                              {26, 0x4210},
                                                              {28, 0x1234},
                                                              {30, 0x2345},
                                                              {38, 0x0333},
                                                              {44, 0x0444},
                                                              {46, 0x0555}}};
    for (const auto& [off, val] : kFixed) PutLe16At(f.bytes, off, val);
    PutLe16At(f.bytes, 20, static_cast<u16>(f.codes / 4));
    PutLe16At(f.bytes, 32, static_cast<u16>(f.list_a / 4));
    PutLe16At(f.bytes, 34, static_cast<u16>(f.list_b / 4));
    PutLe16At(f.bytes, 36, static_cast<u16>(f.cells / 4));
    PutLe16At(f.bytes, 40, static_cast<u16>(f.objects / 4));
    PutLe16At(f.bytes, 42, static_cast<u16>(f.heights / 4));
    return f;
}

bool AcceptsMap(const Bytes& original, const Bytes& candidate) {
    return ValidFieldMap(original, candidate);
}

// --- Field animation helpers ---

Bytes OneCell(u8 u, u8 v = 0) {
    return {byte{0x05}, byte{0xF8}, byte{0xF0}, static_cast<byte>(u), static_cast<byte>(v)};
}

Bytes Anim(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& padding = {}) {
    Bytes out{static_cast<byte>(frames.size()), static_cast<byte>(steps.size())};
    for (const auto& [delay, target] : steps)
        out.insert(out.end(), {static_cast<byte>(delay), static_cast<byte>(target)});
    u16 off = static_cast<u16>(2 * frames.size());
    for (const auto& cells : frames) {
        AppendLe<u16>(out, off);
        off = static_cast<u16>(off + 1 + cells.size());
    }
    for (const auto& cells : frames) {
        out.push_back(static_cast<byte>(cells.size() / 5));
        out.insert(out.end(), cells.begin(), cells.end());
    }
    out.insert(out.end(), padding.begin(), padding.end());
    return out;
}

Bytes AnimSection(const std::vector<Bytes>& records, const std::vector<u8>& slots) {
    Bytes out;
    std::vector<u16> offsets;
    u16 off = static_cast<u16>(slots.size() * 2);
    for (const auto& r : records) {
        offsets.push_back(off);
        off = static_cast<u16>(off + r.size());
    }
    for (const auto s : slots) AppendLe<u16>(out, offsets.at(s));
    for (const auto& r : records) out.insert(out.end(), r.begin(), r.end());
    return out;
}

Bytes AnimTable(const std::vector<Bytes>& sections) {
    Bytes out;
    u32 base = static_cast<u32>(sections.size() * 4);
    for (const auto& part : sections) {
        AppendLe<u32>(out, base);
        base += static_cast<u32>(part.size());
    }
    for (const auto& part : sections) out.insert(out.end(), part.begin(), part.end());
    return out;
}

Bytes OneAnimRecord(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& padding = {}) {
    return AnimTable({AnimSection({Anim(steps, frames, padding)}, {0})});
}

} // namespace

TEST_CASE("Field grid accepts addressable edits and rejects tail or size violations") {
    const auto original = FilledGrid(byte{0x55});
    CHECK(ValidFieldGrid(original, original, 16, 16));
    auto all_aa = FilledGrid(byte{0xAA});
    CHECK(ValidFieldGrid(original, all_aa, 100, 100));
    CHECK(ValidFieldGrid(original, FilledGrid(byte{0x00}), 200, 50));

    auto odd = original;
    odd[0] = byte{0xAA};
    odd[1] = byte{0xF5};
    CHECK(ValidFieldGrid(original, odd, 3, 1));
    odd[1] = byte{0x5A};
    CHECK_FALSE(ValidFieldGrid(original, odd, 3, 1));

    auto one = original;
    one[0] = byte{0xA5};
    CHECK(ValidFieldGrid(original, one, 1, 1));
    one[0] = byte{0x0A};
    CHECK_FALSE(ValidFieldGrid(original, one, 1, 1));
    one[0] = byte{0xA5};
    one[1] = byte{0x54};
    CHECK_FALSE(ValidFieldGrid(original, one, 1, 1));

    auto max_odd = all_aa;
    max_odd[4999] = byte{0xA5};
    CHECK(ValidFieldGrid(original, max_odd, 101, 99));
    max_odd[4999] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(original, max_odd, 101, 99));

    auto grid99 = all_aa;
    grid99[4900] = byte{0xA5};
    for (usize i = 4901; i < grid99.size(); ++i) grid99[i] = original[i];
    CHECK(ValidFieldGrid(original, grid99, 99, 99));
    grid99[4901] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(original, grid99, 99, 99));

    auto tail = original;
    tail[8] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(original, tail, 16, 1));
    tail = original;
    tail[4950] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(original, tail, 99, 100));

    CHECK_FALSE(ValidFieldGrid(original, original, 200, 51));
    CHECK_FALSE(ValidFieldGrid(original, original, 255, 255));
    CHECK_FALSE(ValidFieldGrid(original, original, 0, 5));
    CHECK_FALSE(ValidFieldGrid(original, original, 5, 0));
    CHECK_FALSE(ValidFieldGrid(original, original, 0, 0));
    const std::vector<byte> large(5001, byte{0x55});
    CHECK_FALSE(ValidFieldGrid(std::span{original}.first(4999), std::span{original}.first(4999), 4, 4));
    CHECK_FALSE(ValidFieldGrid(std::span{original}.first(4999), original, 4, 4));
    CHECK_FALSE(ValidFieldGrid(original, std::span{original}.first(4999), 4, 4));
    CHECK_FALSE(ValidFieldGrid(large, original, 4, 4));
    CHECK_FALSE(ValidFieldGrid(original, large, 4, 4));
}

TEST_CASE("Field placement validates actor operands, exits, shapes, and positions") {
    const auto fixture = MakeAreaFixture(3);
    auto applied = fixture.module;
    auto candidate = fixture.module;
    candidate[kActorOffset] = byte{0x05};
    PutBe16(candidate, kActorOffset + 1, 2);
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    PutBytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = byte{0x67};
    REQUIRE(ApplyPlacement(fixture, applied, candidate));
    CHECK(
        (applied == candidate && applied[kActorOffset + 3] == byte{0xAA} && applied[kTerminatorOffset] == byte{0xFF}));

    const auto rejects = [&](const Bytes& bad) {
        auto target = fixture.module;
        CHECK_FALSE(ApplyPlacement(fixture, target, bad));
        CHECK(target == fixture.module);
    };
    {
        auto target = fixture.module;
        CHECK(ApplyPlacement(fixture, target, fixture.module));
    }
    for (usize off : {usize{0x20}, kActorOffset + 10, kModuleOffsetSetup + 1, kTerminatorOffset, kModuleBytes - 1}) {
        auto bad = fixture.module;
        bad[off] ^= byte{1};
        rejects(bad);
    }
    for (u16 scene : {u16{3}, u16{4}}) {
        auto bad = fixture.module;
        PutBe16(bad, kActorOffset + 1, scene);
        rejects(bad);
    }
    for (const auto& [off, val] : std::array<std::pair<usize, u8>, 6>{{{kActorOffset, 0x08},
                                                                       {kActorOffset, 0x12},
                                                                       {kPropOffset, 0xE1},
                                                                       {kActorOffset + 7, 8},
                                                                       {kActorOffset + 6, 2},
                                                                       {kPropOffset + 3, 8}}}) {
        auto bad = fixture.module;
        bad[off] = static_cast<byte>(val);
        rejects(bad);
    }
    auto bad_pos = fixture.module;
    PutBytes(bad_pos, kActorOffset + 6, {0x01, 0x07});
    rejects(bad_pos);
    rejects(Bytes(fixture.module.begin(), fixture.module.end() - 1));
    auto longer = fixture.module;
    longer.push_back(byte{0});
    rejects(longer);
    auto mixed = candidate;
    mixed[kTerminatorOffset] = byte{0x00};
    rejects(mixed);

    for (const auto& pos : std::array<std::array<u8, 4>, 4>{{{0x00u, 0x07u, 0x01u, 0x02u},
                                                             {0x01u, 0x06u, 0x01u, 0x02u},
                                                             {0x01u, 0x01u, 0x01u, 0x04u},
                                                             {0x01u, 0x01u, 0x00u, 0x05u}}}) {
        auto ok = fixture.module;
        PutBytes(ok, kActorOffset + 6, pos);
        auto t = fixture.module;
        CHECK(ApplyPlacement(fixture, t, ok));
    }
    for (const auto& pos : std::array<std::array<u8, 4>, 4>{{{0x01u, 0x07u, 0x01u, 0x02u},
                                                             {0x02u, 0x02u, 0x01u, 0x02u},
                                                             {0x01u, 0x01u, 0x01u, 0x05u},
                                                             {0x01u, 0x01u, 0x02u, 0x00u}}}) {
        auto bad = fixture.module;
        PutBytes(bad, kActorOffset + 6, pos);
        rejects(bad);
    }
}

TEST_CASE("Field placement validates exits, all 15 actor shapes, bounds, and canonical paths") {
    auto fixture = MakeAreaFixture(3);
    AttachFieldExits(fixture);
    auto candidate = fixture.module;
    candidate[kActorOffset] = byte{0x05};
    PutBe16(candidate, kActorOffset + 1, 2);
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    PutBytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = byte{0x67};
    for (usize i = 2; i < 8; ++i) candidate[kExitTableStart + i] = fixture.module[kExitTableStart + kExitRow + i];
    candidate[kExitTableStart + 10] = fixture.module[kExitTableStart + kExitRow + 10];
    auto applied = fixture.module;
    REQUIRE(ApplyPlacement(fixture, applied, candidate));
    CHECK(applied == candidate);
    for (usize bad_off : {kExitTableStart + 2, kExitTableStart + 4, usize{60}}) {
        auto bad = candidate;
        bad[bad_off] ^= byte{1};
        auto t = fixture.module;
        CHECK_FALSE(ApplyPlacement(fixture, t, bad));
    }

    constexpr std::array<ActorShape, 15> kShapes = {{{17, 6, true, true},
                                                     {16, 6, true, true},
                                                     {19, 6, true, true},
                                                     {18, 6, true, true},
                                                     {17, 6, true, true},
                                                     {18, 5, true, true},
                                                     {16, 4, false, true},
                                                     {17, 5, true, true},
                                                     {12, 4, true, true},
                                                     {13, 4, true, true},
                                                     {14, 1, false, true},
                                                     {14, 1, false, true},
                                                     {2, 0, false, false},
                                                     {4, 0, false, false},
                                                     {7, 2, false, false}}};
    auto exe = MakeFieldExecutable(3);
    auto scenes = MakeFieldScenes();
    Bytes mod(kModuleBytes);
    PutLe32At(mod, 0, kFirstAreaModule + 3);
    PutLe32At(mod, kModuleOffsetLoad, kProgram + 0x10);
    std::array<usize, 15> offs{};
    usize at = 0x10;
    for (usize t = 0; t < kShapes.size(); ++t) {
        offs[t] = at;
        WriteActorShape(mod, t, kShapes[t], at);
        at += kShapes[t].size;
    }
    mod[at] = byte{0xFF};
    const FieldPlacement field{3, 8, 6, scenes, exe};
    for (usize t = 0; t < kShapes.size(); ++t) CheckActorShape(field, mod, t, kShapes[t], offs[t]);

    const auto base = MakeAreaFixture(3);
    const auto reject_mod = [&](Bytes m) {
        auto t = m;
        CHECK_FALSE(ApplyFieldPlacement(base.Placement(), t, m));
    };
    for (u32 load_ptr : {kProgram + 0x41u, kProgram + u32{kModuleOffsetLoad}, kProgram + 2u, kProgram + 0x1FEu,
                         kProgram + u32{kModuleOffsetLoad} + 4u, kProgram - 4u}) {
        auto m = base.module;
        PutLe32At(m, kModuleOffsetLoad, load_ptr);
        reject_mod(m);
    }
    auto m = base.module;
    PutLe32At(m, 0, 56);
    reject_mod(m);
    m = base.module;
    m[kModuleOffsetSetup] = byte{0xF2};
    reject_mod(m);
    m = base.module;
    m[kTerminatorOffset] = byte{0x00};
    reject_mod(m);
    m = base.module;
    PutLe32At(m, kModuleOffsetLoad, kProgram + 0xFC);
    m[0xFC] = byte{0x20};
    reject_mod(m);
    m = base.module;
    m.resize(kModuleOffsetLoad + 2);
    reject_mod(m);
    m = base.module;
    m.resize(2);
    reject_mod(m);
    CheckPlacementExeBounds(base);
    CheckPlacementScenesAndDims(base);
}

TEST_CASE("Canonical field area paths and unique entries are guarded") {
    constexpr std::array<std::pair<const char*, u32>, 10> kValid = {{
        {"bin/world00/area000.emi", 0},
        {"bin/world00/area001.emi", 1},
        {"bin/world00/area037.emi", 37},
        {"bin/world01/area038.emi", 38},
        {"bin/world01/area075.emi", 75},
        {"bin/world02/area113.emi", 113},
        {"bin/world03/area114.emi", 114},
        {"bin/world03/area151.emi", 151},
        {"bin/world04/area152.emi", 152},
        {"bin/world04/area199.emi", 199},
    }};
    for (const auto& [path, expected] : kValid) {
        u32 area = 999;
        CHECK(CanonicalFieldArea(path, area));
        CHECK(area == expected);
    }
    for (const auto* path :
         {"bin/world01/area001.emi", "bin/world00/area200.emi", "bin/world00/area01.emi", "BIN/WORLD00/AREA001.EMI",
          "bin/area001.emi", "bin/world04/area000.emi", "bin/world00/area038.emi", "bin/world05/area199.emi",
          "bin/world00/area00a.emi", "bin/world0a/area001.emi", "bin/world00/area001.emi;"}) {
        u32 area = 42;
        CHECK_FALSE(CanonicalFieldArea(path, area));
        CHECK(area == 42);
    }

    const auto fixture = MakeAreaFixture(3);
    EmiArchive archive;
    archive.entries = {{0, 0, kUsaAddresses.map, 0, 0, 0, Bytes(105), {}},
                       {0, 0, kUsaAddresses.cells, 0, 0, 0, Bytes(5000, byte{1}), {}},
                       {0, 0, kUsaAddresses.actors, 0, 0, 0, fixture.scenes, {}},
                       {0, 0, kUsaAddresses.modules[6], 0, 0, 0, fixture.module, {}}};
    FieldArchiveEntries entries;
    REQUIRE(CanonicalFieldEntries(archive, 3, entries));
    CHECK((entries.map_index == 0 && entries.cells_index == 1 && entries.scenes_index == 2 &&
           entries.module_index == 3 && entries.map == archive.entries.data()));
    CHECK_FALSE(CanonicalFieldEntries(archive, 2, entries));
    CHECK_FALSE(CanonicalFieldEntries(archive, 200, entries));
    for (usize i = 0; i < archive.entries.size(); ++i) {
        auto dup = archive;
        dup.entries.push_back(dup.entries[i]);
        CHECK_FALSE(CanonicalFieldEntries(dup, 3, entries));
        auto miss = archive;
        miss.entries.erase(miss.entries.begin() + static_cast<isize>(i));
        CHECK_FALSE(CanonicalFieldEntries(miss, 3, entries));
        auto mis = archive;
        mis.entries[i].file_type = 1;
        CHECK_FALSE(CanonicalFieldEntries(mis, 3, entries));
    }
    auto extra = archive;
    extra.entries.insert(extra.entries.begin(), {0, 0, 0x12345678u, 0, 0, 0, Bytes(4), {}});
    REQUIRE(CanonicalFieldEntries(extra, 3, entries));
    CHECK(
        (entries.map_index == 1 && entries.cells_index == 2 && entries.scenes_index == 3 && entries.module_index == 4));
    auto short_mod = archive;
    short_mod.entries[3].payload.resize(3);
    CHECK_FALSE(CanonicalFieldEntries(short_mod, 3, entries));
}

TEST_CASE("Field exits validate destination copies, distinct donors, invalid rows, and atomicity") {
    const auto f = MakeExitFixture();
    CHECK(ValidExit(f, f.module));
    auto cand = f.module;
    CopyRow(f.module, cand, 0, 1);
    REQUIRE(cand != f.module);
    CHECK(ValidExit(f, cand));
    auto swapped = cand;
    CopyRow(f.module, swapped, 1, 0);
    CHECK(ValidExit(f, swapped));

    auto rejects = [&](const Bytes& bad) { CHECK_FALSE(ValidExit(f, bad)); };
    auto bad = f.module;
    bad[RowAt(0) + 2] = byte{99};
    rejects(bad);
    bad = cand;
    bad[RowAt(0) + 4] ^= byte{1};
    rejects(bad);
    bad = cand;
    bad[RowAt(0) + 10] = byte{4};
    rejects(bad);
    for (usize off : {usize{0}, usize{1}, usize{8}, usize{9}, usize{11}}) {
        bad = f.module;
        bad[RowAt(0) + off] ^= byte{1};
        rejects(bad);
    }
    for (usize off : {usize{0}, usize{40}, f.setup - 1}) {
        bad = f.module;
        bad[off] ^= byte{1};
        rejects(bad);
    }
    for (usize off : {usize{0}, kTablePointer, usize{0x24}, usize{0x28}, kTableCount}) {
        bad = f.module;
        bad[f.load + off] ^= byte{1};
        rejects(bad);
    }
    bad = cand;
    bad[40] ^= byte{1};
    rejects(bad);
    bad = f.module;
    bad.pop_back();
    rejects(bad);
    bad = f.module;
    bad.push_back(byte{0});
    rejects(bad);

    constexpr std::array<std::array<u8, 12>, 9> kInvalidRows = {{
        {0, 0, 2, 0, 0, 1, 0, 1, 2, 1, 1, 0},
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 0, 1, 0},
        {2, 0, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},
        {0, 2, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 3, 1, 0},
        {0, 0, 2, 0, 0, 1, 0, 1, 0, 1, 8, 0},
        {0, 0, 200, 0, 0, 1, 0, 1, 0, 1, 1, 0},
        {0, 0, 0, 0, 128, 1, 0, 2, 0, 1, 1, 0},
        {0, 0, 2, 0, 1, 0, 0, 1, 0, 1, 1, 0},
    }};
    for (const auto& row : kInvalidRows) {
        const auto inv = MakeRows({kDirectA, kDirectB, row});
        CHECK(ValidExit(inv, inv.module));
        auto c = inv.module;
        CopyRow(inv.module, c, 2, 1);
        CHECK_FALSE(ValidExit(inv, c));
        c = inv.module;
        CopyRow(inv.module, c, 0, 2);
        CHECK_FALSE(ValidExit(inv, c));
        c = inv.module;
        CopyRow(inv.module, c, 0, 1);
        CHECK(ValidExit(inv, c));
    }

    auto shared = MakeRows({kDirectA, kDirectB});
    for (usize off : {usize{0}, usize{1}, usize{8}, usize{9}, usize{11}})
        shared.module[RowAt(1) + off] = shared.module[RowAt(0) + off];
    auto donor_copy = shared.module;
    std::ranges::copy_n(shared.module.begin() + static_cast<isize>(RowAt(1)), kExitRow,
                        donor_copy.begin() + static_cast<isize>(RowAt(0)));
    CHECK(ValidExit(shared, donor_copy));
    auto full_donor = f.module;
    std::ranges::copy_n(f.module.begin() + static_cast<isize>(RowAt(1)), kExitRow,
                        full_donor.begin() + static_cast<isize>(RowAt(0)));
    CHECK_FALSE(ValidExit(f, full_donor));
}

TEST_CASE("Field exits reject malformed tables and match all 200 retail area archives") {
    const auto f = MakeExitFixture();
    const auto reject_edit = [&](const ExitFixture& alt) {
        auto bad = alt.module;
        bad[0] ^= byte{1};
        CHECK_FALSE(ValidExit(alt, bad));
    };
    for (u32 addr : {kProgram - 4u, kProgram + static_cast<u32>(f.module.size()), kProgram + 6u, kProgram,
                     kProgram + static_cast<u32>(f.setup), kProgram + static_cast<u32>(f.load)}) {
        auto alt = MakeExitFixture();
        PutLe32At(alt.module, alt.load + kTablePointer, addr);
        reject_edit(alt);
    }
    auto overflow = MakeExitFixture();
    overflow.module[overflow.load + kTableCount] = byte{3};
    reject_edit(overflow);
    auto trunc = MakeExitFixture();
    trunc.module.resize(trunc.load + kTableCount);
    reject_edit(trunc);
    auto no_hdr = MakeExitFixture();
    PutLe32At(no_hdr.module, 0, 0);
    reject_edit(no_hdr);
    auto boundary = MakeRows({kDirectA, kDirectB}, 0);
    auto boundary_edit = boundary.module;
    CopyRow(boundary.module, boundary_edit, 0, 1);
    CHECK(ValidExit(boundary, boundary_edit));
    for (usize bad_setup : {usize{0}, usize{3}, usize{6}, f.load})
        CHECK_FALSE(ValidExitChanges(f.module, f.module, bad_setup, f.load, f.width, f.height));
    CHECK_FALSE(ValidExitChanges(f.module, f.module, f.setup, f.module.size(), f.width, f.height));

    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') return;
    DiscSource disc;
    REQUIRE(disc.Open(source).has_value());
    const auto executable = disc.ReadFile("slus_004.22");
    REQUIRE(executable.has_value());
    std::array<std::string, kAreas> paths;
    std::array<bool, kAreas> seen{};
    for (const auto& entry : disc.ListFiles(".emi")) {
        u32 area{};
        if (!CanonicalFieldArea(entry.path, area)) continue;
        REQUIRE((area < kAreas && !seen[area]));
        paths[area] = entry.path;
        seen[area] = true;
    }
    usize rows_total = 0;
    usize cond_total = 0;
    usize choices_total = 0;
    usize edit_total = 0;
    for (u32 area = 0; area < kAreas; ++area) {
        REQUIRE(seen[area]);
        CheckRetailAreaExits(disc, *executable, paths[area], area, rows_total, cond_total, choices_total, edit_total);
    }
    CHECK((rows_total == 1538u && cond_total == 14u && choices_total == 32u && edit_total == 1492u));
}

TEST_CASE("Field map patch validates round-trip, terrain codes, grid cells, descriptors, and bounds") {
    const auto f = MakeMapPatchFixture();
    const auto& orig = f.bytes;
    CHECK(EncodeArea(ParseArea(orig)) == orig);
    MapFixtureInput no_h;
    no_h.heights = false;
    const auto without_h = MakeMapPatchFixture(no_h);
    CHECK(EncodeArea(ParseArea(without_h.bytes)) == without_h.bytes);
    CHECK(AcceptsMap(orig, orig));

    auto edit = orig;
    edit[f.corners] = byte{0x7f};
    edit[f.corners + 11] = byte{0x80};
    edit[f.heights] = byte{0x80};
    edit[f.heights + 2] = byte{0x7f};
    CHECK(AcceptsMap(orig, edit));

    for (u8 code : std::array<u8, 26>{0x00u, 0x10u, 0x11u, 0x20u, 0x2fu, 0x30u, 0x50u, 0x55u, 0x70u,
                                      0x7fu, 0x80u, 0x88u, 0xa0u, 0xa1u, 0xa2u, 0xa3u, 0xa4u, 0xa6u,
                                      0xa7u, 0xaeu, 0xafu, 0xb0u, 0xb8u, 0xc0u, 0xf0u, 0xfdu}) {
        auto c = orig;
        c[f.codes + 1] = static_cast<byte>(code);
        CHECK_MESSAGE(AcceptsMap(orig, c), code);
    }
    for (u8 code : std::array<u8, 10>{0x01u, 0x12u, 0x40u, 0x56u, 0x89u, 0xa5u, 0xb9u, 0xc1u, 0xfeu, 0xffu}) {
        auto c = orig;
        c[f.codes] = static_cast<byte>(code);
        CHECK_MESSAGE(!AcceptsMap(orig, c), code);
    }

    for (const auto& [idx, word] : std::array<std::pair<usize, u32>, 10>{{{0, 0x30000042u},
                                                                          {0, 0x00000700u},
                                                                          {0, 0x00000100u},
                                                                          {1, 0x00000100u},
                                                                          {2, 0x00000101u},
                                                                          {3, 0x10000100u},
                                                                          {4, 0x0abc0800u},
                                                                          {5, 0x100f0100u},
                                                                          {6, 0x100f0801u},
                                                                          {7, 0x00000000u}}}) {
        auto c = orig;
        PutLe32At(c, f.descriptors + 4 * idx, word);
        CHECK_MESSAGE(AcceptsMap(orig, c), idx);
    }
    for (const auto& [idx, word] : std::array<std::pair<usize, u32>, 9>{{{0, 0x00000102u},
                                                                         {1, 0x10000101u},
                                                                         {2, 0x20000100u},
                                                                         {3, 0x00000801u},
                                                                         {4, 0x10000802u},
                                                                         {5, 0x20000800u},
                                                                         {6, 0x30000701u},
                                                                         {7, 0x000007ffu},
                                                                         {0, 0x00000801u}}}) {
        auto c = orig;
        PutLe32At(c, f.descriptors + 4 * idx, word);
        CHECK_MESSAGE(!AcceptsMap(orig, c), idx);
    }

    for (u16 val : {u16{0}, u16{1}, u16{7}}) {
        auto c = orig;
        PutLe16At(c, f.grid, val);
        CHECK(AcceptsMap(orig, c));
    }
    for (u16 val : {u16{8}, u16{0xffff}}) {
        auto c = orig;
        PutLe16At(c, f.grid, val);
        CHECK_FALSE(AcceptsMap(orig, c));
    }
    CHECK_FALSE(AcceptsMap(orig, without_h.bytes));
    CHECK_FALSE(AcceptsMap(without_h.bytes, orig));
    for (usize at :
         {usize{22},          usize{24},    usize{26},      usize{28},  usize{30},       usize{38},      usize{44},
          usize{46},          f.rects[0],   f.quads[0] + 7, f.rects[1], f.quads[1] + 15, f.code_padding, f.grid_padding,
          f.grid_padding + 1, f.list_a + 3, f.list_b + 4,   f.objects,  f.objects + 4,   f.cells + 1,    f.cells + 5}) {
        auto c = orig;
        c[at] = Flipped(c[at]);
        CHECK_MESSAGE(!AcceptsMap(orig, c), at);
    }
    CHECK_FALSE(AcceptsMap(orig, Bytes(orig.begin(), orig.end() - 1)));
    auto longer = orig;
    longer.push_back(byte{0});
    CHECK_FALSE(AcceptsMap(orig, longer));
    CHECK_FALSE(AcceptsMap(orig, Bytes{}));
    CHECK_FALSE(AcceptsMap(Bytes{}, orig));
}

TEST_CASE("Field animation validates show steps, boundaries, and all 200 USA area scripts") {
    const auto first = Anim({{5, 0}, {3, 1}, {128, 1}}, {OneCell(16, 32), {}}, {byte{}});
    const auto source = AnimTable(
        {AnimSection({first, Anim({}, {})}, {0, 1, 0}), AnimSection({Anim({{4, 0}, {4, 1}}, {{}}, {byte{}})}, {0})});
    REQUIRE(source.size() == 48);
    auto cand = source;
    for (usize off = 0; off < source.size(); ++off) {
        const bool delay = off == 16 || off == 18 || off == 40;
        const bool pose = off == 17 || off == 19;
        for (u32 val = 0; val < 256; ++val) {
            cand[off] = static_cast<byte>(val);
            const bool allowed = source[off] == cand[off] || (delay && val < 128) || (pose && val < 2);
            REQUIRE_MESSAGE(ValidFieldAnimation(source, cand) == allowed, "offset " << off << " value " << val);
        }
        cand[off] = source[off];
    }

    const std::vector<Bytes> frames{OneCell(0), OneCell(16)};
    const Bytes base = OneAnimRecord({{3, 0}, {4, 1}, {0x80, 1}}, frames);
    CHECK(ValidFieldAnimation(base, OneAnimRecord({{7, 1}, {4, 1}, {0x80, 1}}, frames)));
    for (const auto& bad :
         {OneAnimRecord({{128, 0}, {4, 1}, {0x80, 1}}, frames), OneAnimRecord({{3, 0}, {4, 1}, {0x81, 1}}, frames),
          OneAnimRecord({{3, 0}, {4, 1}, {0x80, 0}}, frames), OneAnimRecord({{3, 0}, {4, 1}, {5, 1}}, frames),
          OneAnimRecord({{3, 0}, {4, 2}, {0x80, 1}}, frames),
          OneAnimRecord({{3, 0}, {4, 1}, {0x80, 1}}, {OneCell(0), OneCell(17)})})
        CHECK_FALSE(ValidFieldAnimation(base, bad));

    const Bytes largest = OneAnimRecord({{0, 0}}, {OneCell(0)});
    const Bytes padded = OneAnimRecord({{0, 0}}, {OneCell(0)}, Bytes(65536 - largest.size(), byte{0}));
    CHECK(ValidFieldAnimation(padded, OneAnimRecord({{127, 0}}, {OneCell(0)}, Bytes(65536 - largest.size(), byte{0}))));
    const Bytes oversize = OneAnimRecord({{0, 0}}, {OneCell(0)}, Bytes(65537 - largest.size(), byte{0}));
    CHECK_FALSE(ValidFieldAnimation(oversize, oversize));
    const Bytes malformed{byte{4}, byte{0}, byte{0}, byte{0}, byte{2}};
    CHECK_FALSE(ValidFieldAnimation(malformed, malformed));
    CHECK_FALSE(ValidFieldAnimation({}, {}));

    const char* disc_path = std::getenv("BOF3_DISC");
    if (!disc_path || *disc_path == '\0') return;
    DiscCueReader disc;
    REQUIRE(disc.Open(disc_path).has_value());
    usize records = 0;
    usize steps = 0;
    for (u32 area = 0; area < kAreas; ++area) {
        char path[64];
        std::snprintf(path, sizeof(path), "bin/world%02u/area%03u.emi", std::min(area / 38u, 4u), area);
        const auto raw = disc.ReadFile(path);
        REQUIRE(raw.has_value());
        usize found = 0;
        const auto emi = ParseEmi(*raw);
        for (const auto& entry : emi.entries) {
            if (entry.file_type != 0 || entry.ram_ptr != kUsaAddresses.area_script) continue;
            ++found;
            CHECK(ValidFieldAnimation(entry.payload, entry.payload));
            const auto script = ParseScript(entry.payload);
            for (const auto& part : script.Sections())
                for (const auto& rec : part.records) {
                    ++records;
                    if (rec) steps += rec->steps.size();
                }
        }
        CHECK(found == 1);
    }
    CHECK((records == 13487 && steps == 65816));
}

TEST_CASE("Cooked schema decoders reject truncated high-count blobs without OOM") {
    // 16-byte truncated FieldMap claiming 16M bytes for area_id string.
    std::vector<byte> bad_area(16u, byte{0});
    StoreLe<u32>(bad_area.data(), 16u * 1024u * 1024u - 1u);
    CHECK_FALSE(DecodeFieldMap(bad_area).has_value());

    // Truncated CookedCatalog claiming 10M system messages in 8 bytes.
    std::vector<byte> bad_cat(8u, byte{0});
    StoreLe<u32>(bad_cat.data(), 10u * 1024u * 1024u);
    GameContent out_content{};
    CHECK_FALSE(DecodeCookedCatalog(bad_cat, out_content).has_value());

    // Dense RenderImageTable claiming 1M images in 9 bytes.
    std::vector<byte> bad_dense(9u, byte{0});
    bad_dense[0] = byte{0}; // sparse = false
    StoreLe<u32>(bad_dense.data() + 1u, 1024u * 1024u);
    CHECK_FALSE(DecodeRenderImageTable(bad_dense).has_value());

    // Sparse RenderImageTable claiming excessive total slots (> 65536).
    std::vector<byte> bad_sparse(9u, byte{0});
    bad_sparse[0] = byte{1}; // sparse = true
    StoreLe<u32>(bad_sparse.data() + 1u, 1000000u);
    CHECK_FALSE(DecodeRenderImageTable(bad_sparse).has_value());

    // BattleAnimationShard claiming 1000 populated entries in 12 bytes.
    std::vector<byte> bad_shard(12u, byte{0});
    StoreLe<u32>(bad_shard.data() + 0u, 2000u);
    StoreLe<u32>(bad_shard.data() + 4u, 1000u);
    std::vector<BattleAnimation> anims{};
    CHECK_FALSE(DecodeBattleAnimationShard(bad_shard, anims).has_value());

    // Valid FieldMap round-trip still succeeds cleanly.
    FieldMap valid{};
    valid.area_id = "area024";
    valid.display_name = "Dauna Mine";
    valid.width = 2u;
    valid.height = 2u;
    const auto encoded = EncodeFieldMap(valid);
    const auto decoded = DecodeFieldMap(encoded);
    REQUIRE(decoded.has_value());
    CHECK(decoded->area_id == "area024");
    CHECK(decoded->width == 2u);
}

TEST_CASE("DecodeRoute rejects malformed row, header, base addresses, and truncated executables without OOB") {
    Placement npc{};
    npc.position = Vec2{4.0f, 4.0f};

    // Short row (< 17 bytes) and short header (< 20 bytes) are rejected cleanly.
    std::vector<byte> short_row(8u, byte{0});
    std::vector<byte> short_header(8u, byte{0});
    std::vector<byte> module(64u, byte{0});
    std::vector<byte> exe(64u, byte{0});
    DecodeRoute(npc, short_row, module, short_header, exe);
    CHECK(npc.waypoints.empty());

    // Header directory below kBase must not unsigned-underflow.
    std::vector<byte> row(20u, byte{0});
    row[0] = byte{0x20};  // family 2
    row[11] = byte{0x01}; // speed index 1
    row[16] = byte{0x00}; // script index 0
    std::vector<byte> header(32u, byte{0});
    StoreLe<u32>(header.data() + 16u, 0x00001000u); // < kUsaAddresses.modules[6]
    DecodeRoute(npc, row, module, header, exe);
    CHECK(npc.waypoints.empty());

    // Valid directory/program pointing to a move op with truncated executable throws speed table error cleanly.
    const u32 base = kUsaAddresses.modules[6];
    StoreLe<u32>(header.data() + 16u, base + 8u);
    StoreLe<u32>(module.data() + 8u, base + 16u);
    module[16] = byte{0x11}; // move direction 0, 1 step
    module[17] = byte{0xFF}; // end
    CHECK_THROWS(DecodeRoute(npc, row, module, header, exe));
}

TEST_CASE("DiscSource::ReadFileShared shares cached LRU buffers and IndexStreams probes prefix-bounded sectors") {
    const fixtures::TemporaryDirectory temp{};
    const auto write_bin = [](const std::filesystem::path& p, const std::vector<byte>& data) {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary);
        if (!data.empty()) {
            out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        }
    };
    const auto str_bytes = [](std::string_view s) {
        std::vector<byte> out(s.size());
        for (usize i = 0u; i < s.size(); ++i) out[i] = static_cast<byte>(s[i]);
        return out;
    };

    write_bin(temp.Path() / "SYSTEM.CNF", str_bytes("BOOT = cdrom:\\SLUS_004.22;1\r\n"));
    write_bin(temp.Path() / "SLUS_004.22", str_bytes("PS-X EXE"));
    write_bin(temp.Path() / "bin/area001.emi", str_bytes("payload-bytes-0123456789"));

    // Build two 2336-byte Mode-2 XA .str files:
    // 1) movie.str: 120 sectors, sector 0 is video -> IndexStreams stops on sector 0 and emits TrackKind::Movie.
    // 2) audio.str: 120 sectors, channels 1 & 3 in sectors 0..15, channel 99 at sector 100 (beyond 64-sector prefix).
    constexpr usize kXaSectorBytes = bof3::assets::codecs::xa::kSectorBytes;
    constexpr usize kTotalSectors = 120u;
    const auto make_sector = [](u8 channel, u8 submode, u8 coding) {
        std::vector<byte> sec(kXaSectorBytes, byte{0});
        // Valid 8-byte XA subheader: [file, channel, submode, coding] repeated twice.
        sec[0] = byte{1u};
        sec[1] = byte{channel};
        sec[2] = byte{submode};
        sec[3] = byte{coding};
        sec[4] = byte{1u};
        sec[5] = byte{channel};
        sec[6] = byte{submode};
        sec[7] = byte{coding};
        return sec;
    };

    std::vector<byte> movie_bytes;
    movie_bytes.reserve(kTotalSectors * kXaSectorBytes);
    const auto video_sec = make_sector(0u, 0x02u, 0x00u); // video submode bit (0x02)
    for (usize s = 0u; s < kTotalSectors; ++s) {
        movie_bytes.insert(movie_bytes.end(), video_sec.begin(), video_sec.end());
    }
    write_bin(temp.Path() / "logo/movie.str", movie_bytes);

    std::vector<byte> audio_bytes;
    audio_bytes.reserve(kTotalSectors * kXaSectorBytes);
    const auto ch1_sec = make_sector(1u, 0x04u, 0x01u); // audio submode bit (0x04), stereo 37.8kHz
    const auto ch3_sec = make_sector(3u, 0x04u, 0x01u);
    const auto ch99_sec = make_sector(99u, 0x04u, 0x01u);
    for (usize s = 0u; s < kTotalSectors; ++s) {
        const auto* src = &ch3_sec;
        if (s == 100u) {
            src = &ch99_sec;
        } else if (s % 2u == 0u) {
            src = &ch1_sec;
        }
        audio_bytes.insert(audio_bytes.end(), src->begin(), src->end());
    }
    write_bin(temp.Path() / "bin/sce_xa/audio.str", audio_bytes);

    DiscSource disc{};
    REQUIRE(disc.Open(temp.Path().string()).has_value());

    // ReadFileShared caches a shared_ptr<const std::vector<byte>> and returns the exact same allocation on hit.
    const auto first = disc.ReadFileShared("bin/area001.emi");
    REQUIRE(first.has_value());
    REQUIRE(*first != nullptr);
    const auto second = disc.ReadFileShared("BIN/AREA001.EMI");
    REQUIRE(second.has_value());
    CHECK(first->get() == second->get());
    CHECK((*first)->size() == 24u);
    CHECK(disc.CacheStats().hits >= 1u);

    // IndexStreams detects video movie and prefix-bounded XA channels without scanning sector 100.
    std::vector<Track> tracks{};
    IndexStreams(disc, tracks);
    bool found_movie = false;
    bool found_ch1 = false;
    bool found_ch3 = false;
    bool found_ch99 = false;
    for (const auto& t : tracks) {
        if (t.path == "logo/movie.str" && t.kind == TrackKind::Movie) found_movie = true;
        if (t.path == "bin/sce_xa/audio.str" && t.kind == TrackKind::Xa && t.index == 1u) found_ch1 = true;
        if (t.path == "bin/sce_xa/audio.str" && t.kind == TrackKind::Xa && t.index == 3u) found_ch3 = true;
        if (t.path == "bin/sce_xa/audio.str" && t.kind == TrackKind::Xa && t.index == 99u) found_ch99 = true;
    }
    CHECK(found_movie);
    CHECK(found_ch1);
    CHECK(found_ch3);
    CHECK_FALSE(found_ch99);
}

TEST_CASE("semantic_vfs: bof3_texture_movie_fallback_and_raw_virtual_emi") {
    static constexpr u8 kRed1x1Png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    };
    const Bytes png_bytes{reinterpret_cast<const byte*>(kRed1x1Png),
                          reinterpret_cast<const byte*>(kRed1x1Png) + sizeof(kRed1x1Png)};
    const auto str_bytes = [](StrView s) {
        return Bytes{reinterpret_cast<const byte*>(s.data()), reinterpret_cast<const byte*>(s.data() + s.size())};
    };

    auto sem_mount = io::MakeMemoryMount({
        {"assets/textures/title_mural.png", png_bytes},
        {"assets/movies/opening.webm", str_bytes("WEBM_OPENING")},
    });
    REQUIRE(sem_mount.has_value());
    core::SemanticVfs svfs;
    (void)svfs.AddMount(*sem_mount, 10, "pack.hd");

    // 1. Semantic texture wins when present; falls back cleanly to retail TIM/EMI callback when absent.
    bool retail_called = false;
    const auto retail_fallback = [&]() {
        retail_called = true;
        sim::RenderImage img{};
        img.width = 2u;
        img.height = 1u;
        img.rgba = {byte{0x10}, byte{0x20}, byte{0x30}, byte{0xFF}, byte{0x40}, byte{0x50}, byte{0x60}, byte{0xFF}};
        return img;
    };

    const auto hd_img = LoadSemanticTextureOrFallback(&svfs, "title_mural", retail_fallback);
    CHECK_FALSE(retail_called);
    CHECK(hd_img.width == 1u);
    CHECK(hd_img.height == 1u);
    REQUIRE(hd_img.rgba.size() == 4u);
    CHECK(hd_img.rgba[0] == byte{0xFF});

    const auto fallback_img = LoadSemanticTextureOrFallback(&svfs, "unreplaced_tim", retail_fallback);
    CHECK(retail_called);
    CHECK(fallback_img.width == 2u);
    CHECK(fallback_img.rgba[0] == byte{0x10});

    // 2. Semantic movie resolves WebM when AV1 is enabled, falling back cleanly to retail .str when off.
    const fixtures::TemporaryDirectory temp;
    const auto write_bin = [](const std::filesystem::path& p, const Bytes& data) {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary);
        REQUIRE(out.good());
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    };
    write_bin(temp.Path() / "SYSTEM.CNF", str_bytes("BOOT = cdrom:\\SLUS_004.22;1\r\n"));
    write_bin(temp.Path() / "SLUS_004.22", str_bytes("PS-X EXE"));
    write_bin(temp.Path() / "logo/movie.str", Bytes(bof3::assets::codecs::xa::kSectorBytes, byte{0}));

    DiscSource disc{};
    REQUIRE(disc.Open(temp.Path().string()).has_value());

    const auto mv_av1 =
        ResolveMovieAsset(&svfs, "opening", disc, "logo/movie.str", core::MovieResolveOptions{.av1_capable = true});
    REQUIRE(mv_av1.has_value());
    CHECK(mv_av1->kind == ResolvedMovieAsset::SourceKind::SemanticWebm);
    CHECK(mv_av1->path == "assets/movies/opening.webm");

    const auto mv_fallback =
        ResolveMovieAsset(&svfs, "opening", disc, "logo/movie.str", core::MovieResolveOptions{.av1_capable = false});
    REQUIRE(mv_fallback.has_value());
    CHECK(mv_fallback->kind == ResolvedMovieAsset::SourceKind::RetailStr);
    CHECK(mv_fallback->path == "logo/movie.str");

    // 3. virtual_emi.cpp remains strictly a raw emi/<archive>/<slot>.bin slot adapter,
    // ignoring semantic assets/ namespaces without modifying the base archive.
    const AreaFixture fixture = MakeAreaFixture();
    const EmiArchive base = ParseEmi(fixture.archive);
    const io::Vfs raw_vfs = svfs.BuildVfs();
    const auto resolved_emi = ResolvePolicyVirtualEmi(base, raw_vfs, "bin/world00/area001.emi");
    REQUIRE(resolved_emi.has_value());
    CHECK(resolved_emi->overlay_bytes == 0u);
    CHECK(resolved_emi->archive.entries.size() == base.entries.size());
    CHECK(resolved_emi->archive.entries[0].payload == base.entries[0].payload);
}
