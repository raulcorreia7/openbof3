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
#include <cstdio>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <initializer_list>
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
using fixtures::PutBe16;
using fixtures::PutLe16;
using fixtures::PutLe32;
using fixtures::ToBytes;
using fixtures::WriteBinaryFile;
using fixtures::WriteTextFile;
using Bytes = std::vector<byte>;
using Grid = std::array<byte, 5000>;
using Step = std::pair<u8, u8>;

constexpr u32 kAreas = 200, kFirstAreaModule = 52, kProgram = kUsaAddresses.modules[6];
constexpr u32 kAreaLoads = 0x8017F974u, kExeBase = 0x8017F800u;
constexpr usize kSectorSize = 2048u, kModuleOffsetSetup = 0x40, kModuleOffsetLoad = 0x100, kModuleBytes = 0x200;
constexpr usize kActorOffset = kModuleOffsetSetup + 3, kPropOffset = kActorOffset + 17;
constexpr usize kNpcOffset = kPropOffset + 7, kTerminatorOffset = kNpcOffset + 16;
constexpr usize kExitRow = 12, kExitTableStart = 4, kTablePointer = 0x20, kTableCount = 0x30, kMapHeaderBytes = 48;

constexpr std::array<u8, 12> kDirectA = {0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0};
constexpr std::array<u8, 12> kDirectB = {1, 0, 1, 0, 128, 1, 0, 2, 1, 2, 5, 0};
constexpr std::array<u8, 12> kConditional = {0, 1, 255, 255, 0, 0, 0, 0, 0, 1, 0, 0};

usize Align4(usize v) noexcept {
    return (v + 3u) & ~usize{3u};
}
usize RowAt(usize i) noexcept {
    return 4 + i * kExitRow;
}
void PutBytes(Bytes& out, usize at, std::initializer_list<u8> vals) {
    if (at + vals.size() <= out.size())
        for (u8 v : vals) out[at++] = static_cast<byte>(v);
}
void PutRow(Bytes& out, usize at, const std::array<u8, 12>& row) {
    for (usize i = 0; i < 12; ++i) out[at + i] = static_cast<byte>(row[i]);
}
u32 FirstWord(std::span<const byte> p) {
    u32 w = 0;
    for (usize i = 0; i < p.size() && i < 4; ++i) w |= std::to_integer<u32>(p[i]) << (i * 8);
    return w;
}
usize FieldTableOffset(u32 area, u32 base = kExeBase) noexcept {
    return kSectorSize + static_cast<usize>(kAreaLoads - base) + static_cast<usize>(area) * sizeof(u32);
}
Grid FilledGrid(byte v) {
    Grid g{};
    g.fill(v);
    return g;
}

Bytes MakeFieldMap(usize w, usize h) {
    const usize cnt = w * h;
    Bytes out(kMapHeaderBytes, byte{0});
    auto mark = [&](usize pos, usize val) { PutLe16(out, pos, static_cast<u16>(val / 4)); };
    out[0] = static_cast<byte>(w);
    out[1] = static_cast<byte>(h);
    usize at = kMapHeaderBytes + 4 * cnt;
    out.resize(at, byte{0});
    mark(20, at);
    at += Align4(cnt);
    out.resize(at, byte{0});
    mark(2, at);
    at += Align4(2 * cnt);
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
    Bytes s(4 + 3 * 8, byte{0});
    PutLe32(s, 0, 3);
    PutLe16(s, 4, 1);
    s[11] = byte{5};
    PutLe16(s, 12, 2);
    s[19] = byte{5};
    PutLe16(s, 20, 3);
    s[27] = byte{9};
    return s;
}

Bytes MakeFieldModule(u32 area = 1) {
    Bytes m(kModuleBytes, byte{0});
    PutLe32(m, 0, kFirstAreaModule + area);
    PutLe32(m, kModuleOffsetLoad, kProgram + kModuleOffsetSetup);
    PutBytes(m, kModuleOffsetSetup, {0xF0, 0x02, 0x03});
    PutBytes(m, kActorOffset,
             {0x02, 0x00, 0x01, 0xAA, 0xBB, 0xCC, 0x00, 0x01, 0x01, 0x02, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6});
    PutBytes(m, kPropOffset, {0xE0, 0x22, 0x00, 0x02, 0x00, 0x03, 0x33});
    PutBytes(m, kNpcOffset,
             {0x60, 0x11, 0x12, 0x13, 0x01, 0x03, 0x00, 0x04, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7});
    m[kTerminatorOffset] = byte{0xFF};
    return m;
}

Bytes MakeFieldExecutable(u32 area = 1) {
    Bytes exe(4096, byte{0});
    PutBytes(exe, 0, {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'});
    PutLe32(exe, 0x18, kExeBase);
    PutLe32(exe, FieldTableOffset(area), kProgram + kModuleOffsetLoad);
    return exe;
}

struct AreaFixture {
    u32 area = 1;
    u8 width = 8, height = 6;
    Bytes map, cells, scenes, module, executable, archive;
    [[nodiscard]] FieldPlacement Placement() const { return {area, width, height, scenes, executable}; }
};

Bytes MakeFieldArchive(const AreaFixture& f) {
    EmiArchive a;
    a.version = 0x76543210u;
    a.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    a.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 4 * kEmiTocEntrySize, byte{0xd7});
    a.trailing_padding.assign(kEmiSectorSize, byte{0xa5});
    auto add = [&](const Bytes& pl, u32 addr, byte fill, u16 unk) {
        const usize al = (pl.size() + kEmiSectorSize - 1) & ~(kEmiSectorSize - 1);
        EmiEntry e{0, 0, addr, FirstWord(pl), 0, unk, pl, {}};
        e.padding.assign(al - pl.size(), fill);
        a.entries.push_back(std::move(e));
    };
    add(f.map, kUsaAddresses.map, byte{0x31}, 0xa100);
    add(f.cells, kUsaAddresses.cells, byte{0x32}, 0xa101);
    add(f.scenes, kUsaAddresses.actors, byte{0x33}, 0xa102);
    add(f.module, kUsaAddresses.modules[6], byte{0x34}, 0xa103);
    return EncodeEmi(a);
}

AreaFixture MakeAreaFixture(u32 area = 1) {
    AreaFixture f{};
    f.area = area;
    f.map = MakeFieldMap(8, 6);
    f.cells = Bytes(5000, byte{0x12});
    f.scenes = MakeFieldScenes();
    f.module = MakeFieldModule(area);
    f.executable = MakeFieldExecutable(area);
    f.archive = MakeFieldArchive(f);
    return f;
}

struct ExitFixture {
    Bytes module;
    usize setup = 0, load = 0;
    u8 width = 2, height = 2;
};

ExitFixture MakeRows(std::initializer_list<std::array<u8, 12>> rows, usize pad = 8) {
    ExitFixture f;
    f.setup = Align4(4 + rows.size() * kExitRow + pad);
    f.load = f.setup + 16;
    f.module.assign(f.load + 52, byte{0});
    PutLe32(f.module, 0, kFirstAreaModule);
    usize at = 4;
    for (const auto& r : rows) {
        PutRow(f.module, at, r);
        at += kExitRow;
    }
    PutLe32(f.module, f.load, kProgram + static_cast<u32>(f.setup));
    PutLe32(f.module, f.load + kTablePointer, kProgram + 4);
    f.module[f.load + kTableCount] = static_cast<byte>(rows.size() - 1);
    return f;
}

bool ValidExitChanges(std::span<const byte> orig, std::span<const byte> cand, usize setup, usize load, u8 w, u8 h) {
    Bytes copy(orig.begin(), orig.end());
    const bool ok = ApplyExitChanges(copy, cand, setup, load, w, h);
    CHECK(ok ? (std::ranges::equal(std::span(copy).first(setup), cand.first(setup)) &&
                std::ranges::equal(std::span(copy).subspan(setup), orig.subspan(setup)))
             : std::ranges::equal(copy, orig));
    return ok;
}
bool ValidExit(const ExitFixture& f, const Bytes& cand) {
    return ValidExitChanges(f.module, cand, f.setup, f.load, f.width, f.height);
}
void CopyRow(const Bytes& orig, Bytes& cand, usize dst, usize src) {
    for (usize i = 2; i < 8; ++i) cand[RowAt(dst) + i] = orig[RowAt(src) + i];
    cand[RowAt(dst) + 10] = orig[RowAt(src) + 10];
}

struct MapPatchFixture {
    Bytes bytes;
    usize corners = 0, codes = 0, code_pad = 0, grid = 0, grid_pad = 0, descs = 0;
    std::array<usize, 4> rects{}, quads{};
    usize list_a = 0, list_b = 0, objects = 0, cells = 0, heights = 0;
};

MapPatchFixture MakeMapPatchFixture(bool with_heights = true) {
    constexpr u8 kW = 3;
    constexpr u8 kH = 1;
    constexpr usize kCnt = 3;
    MapPatchFixture f;
    f.corners = kMapHeaderBytes;
    f.codes = f.corners + 4 * kCnt;
    f.code_pad = f.codes + kCnt;
    f.grid = f.codes + Align4(kCnt);
    f.grid_pad = f.grid + 2 * kCnt;
    const usize grid_padded = f.grid + Align4(2 * kCnt);
    f.bytes.assign(grid_padded, byte{});
    for (usize c = 0; c < kCnt; ++c) f.bytes[f.codes + c] = byte{0x20};
    std::fill(f.bytes.begin() + static_cast<isize>(f.code_pad), f.bytes.begin() + static_cast<isize>(f.grid),
              byte{0xe5});
    std::fill(f.bytes.begin() + static_cast<isize>(f.grid_pad), f.bytes.begin() + static_cast<isize>(grid_padded),
              byte{0xd5});
    f.descs = f.bytes.size();
    for (u32 word :
         {0x00000000u, 0x00000010u, 0x00000100u, 0x00000101u, 0x00000800u, 0x10000100u, 0x10000801u, 0x00ab0101u})
        AppendLe(f.bytes, word);
    constexpr std::array<u8, 4> kRc{2, 1, 0, 0};
    constexpr std::array<u8, 4> kQc{1, 2, 0, 0};
    for (usize b = 0; b < 4; ++b) {
        f.rects[b] = f.bytes.size();
        for (usize i = 0; i < usize{kRc[b]} * 4; ++i) f.bytes.push_back(static_cast<byte>(0x20u + i));
        f.quads[b] = f.bytes.size();
        for (usize i = 0; i < usize{kQc[b]} * 8; ++i) f.bytes.push_back(static_cast<byte>(0x60u + i));
    }
    f.list_a = f.bytes.size();
    AppendLe<u16>(f.bytes, 0x2211u);
    f.bytes.insert(f.bytes.end(), {byte{1}, byte{0x33}});
    AppendLe<u32>(f.bytes, 0u);
    f.list_b = f.bytes.size();
    AppendLe<u16>(f.bytes, 0x5544u);
    f.bytes.insert(f.bytes.end(), {byte{2}, byte{0x66}});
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
    f.bytes.insert(f.bytes.end(), {byte{1}, byte{0x99}});
    AppendLe<u32>(f.bytes, 0u);
    f.heights = f.bytes.size();
    if (with_heights)
        for (usize c = 0; c < kCnt; ++c) f.bytes.push_back(static_cast<byte>(0x11u + c));

    f.bytes[0] = byte{kW};
    f.bytes[1] = byte{kH};
    PutLe16(f.bytes, 2, static_cast<u16>(f.grid / 4));
    for (usize b = 0; b < 4; ++b) {
        PutLe16(f.bytes, 4 + 4 * b, static_cast<u16>(f.rects[b] / 4));
        PutLe16(f.bytes, 6 + 4 * b, static_cast<u16>(f.quads[b] / 4));
    }
    for (const auto& [o, v] : std::array<std::pair<usize, u16>, 8>{{{22, 0x0111},
                                                                    {24, 0x0222},
                                                                    {26, 0x4210},
                                                                    {28, 0x1234},
                                                                    {30, 0x2345},
                                                                    {38, 0x0333},
                                                                    {44, 0x0444},
                                                                    {46, 0x0555}}})
        PutLe16(f.bytes, o, v);
    PutLe16(f.bytes, 20, static_cast<u16>(f.codes / 4));
    PutLe16(f.bytes, 32, static_cast<u16>(f.list_a / 4));
    PutLe16(f.bytes, 34, static_cast<u16>(f.list_b / 4));
    PutLe16(f.bytes, 36, static_cast<u16>(f.cells / 4));
    PutLe16(f.bytes, 40, static_cast<u16>(f.objects / 4));
    PutLe16(f.bytes, 42, static_cast<u16>(f.heights / 4));
    return f;
}

Bytes OneCell(u8 u, u8 v = 0) {
    return {byte{0x05}, byte{0xF8}, byte{0xF0}, static_cast<byte>(u), static_cast<byte>(v)};
}
Bytes Anim(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& pad = {}) {
    Bytes out{static_cast<byte>(frames.size()), static_cast<byte>(steps.size())};
    for (const auto& [d, t] : steps) out.insert(out.end(), {static_cast<byte>(d), static_cast<byte>(t)});
    u16 off = static_cast<u16>(2 * frames.size());
    for (const auto& c : frames) {
        AppendLe<u16>(out, off);
        off = static_cast<u16>(off + 1 + c.size());
    }
    for (const auto& c : frames) {
        out.push_back(static_cast<byte>(c.size() / 5));
        out.insert(out.end(), c.begin(), c.end());
    }
    out.insert(out.end(), pad.begin(), pad.end());
    return out;
}
Bytes AnimSection(const std::vector<Bytes>& recs, const std::vector<u8>& slots) {
    Bytes out;
    std::vector<u16> offs;
    u16 off = static_cast<u16>(slots.size() * 2);
    for (const auto& r : recs) {
        offs.push_back(off);
        off = static_cast<u16>(off + r.size());
    }
    for (u8 s : slots) AppendLe<u16>(out, offs[s]);
    for (const auto& r : recs) out.insert(out.end(), r.begin(), r.end());
    return out;
}
Bytes AnimTable(const std::vector<Bytes>& secs) {
    Bytes out;
    u32 base = static_cast<u32>(secs.size() * 4);
    for (const auto& p : secs) {
        AppendLe<u32>(out, base);
        base += static_cast<u32>(p.size());
    }
    for (const auto& p : secs) out.insert(out.end(), p.begin(), p.end());
    return out;
}
Bytes OneAnimRecord(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& pad = {}) {
    return AnimTable({AnimSection({Anim(steps, frames, pad)}, {0})});
}

} // namespace

TEST_CASE("Field grid accepts addressable edits and rejects tail or size violations") {
    const auto orig = FilledGrid(byte{0x55});
    const auto all_aa = FilledGrid(byte{0xAA});
    CHECK((ValidFieldGrid(orig, orig, 16, 16) && ValidFieldGrid(orig, all_aa, 100, 100) &&
           ValidFieldGrid(orig, FilledGrid(byte{0}), 200, 50)));
    auto odd = orig;
    odd[0] = byte{0xAA};
    odd[1] = byte{0xF5};
    CHECK(ValidFieldGrid(orig, odd, 3, 1));
    odd[1] = byte{0x5A};
    CHECK_FALSE(ValidFieldGrid(orig, odd, 3, 1));
    auto one = orig;
    one[0] = byte{0xA5};
    CHECK(ValidFieldGrid(orig, one, 1, 1));
    one[0] = byte{0x0A};
    CHECK_FALSE(ValidFieldGrid(orig, one, 1, 1));
    one[0] = byte{0xA5};
    one[1] = byte{0x54};
    CHECK_FALSE(ValidFieldGrid(orig, one, 1, 1));
    auto max_odd = all_aa;
    max_odd[4999] = byte{0xA5};
    CHECK(ValidFieldGrid(orig, max_odd, 101, 99));
    max_odd[4999] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(orig, max_odd, 101, 99));
    auto g99 = all_aa;
    g99[4900] = byte{0xA5};
    for (usize i = 4901; i < g99.size(); ++i) g99[i] = orig[i];
    CHECK(ValidFieldGrid(orig, g99, 99, 99));
    g99[4901] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(orig, g99, 99, 99));
    auto tail = orig;
    tail[8] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(orig, tail, 16, 1));
    tail = orig;
    tail[4950] = byte{0xAA};
    CHECK_FALSE(ValidFieldGrid(orig, tail, 99, 100));
    for (const auto& [w, h] : std::array<std::pair<u8, u8>, 5>{{{200, 51}, {255, 255}, {0, 5}, {5, 0}, {0, 0}}})
        CHECK_FALSE(ValidFieldGrid(orig, orig, w, h));
    const Bytes large(5001, byte{0x55});
    CHECK_FALSE(ValidFieldGrid(std::span{orig}.first(4999), orig, 4, 4));
    CHECK_FALSE(ValidFieldGrid(orig, std::span{orig}.first(4999), 4, 4));
    CHECK_FALSE(ValidFieldGrid(large, orig, 4, 4));
    CHECK_FALSE(ValidFieldGrid(orig, large, 4, 4));
}

TEST_CASE("Field placement validates operands, exits, all 15 actor shapes, exe/scene bounds, and canonical paths") {
    auto fix = MakeAreaFixture(3);
    auto cand = fix.module;
    cand[kActorOffset] = byte{0x05};
    PutBe16(cand, kActorOffset + 1, 2);
    PutBytes(cand, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    PutBytes(cand, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    cand[kNpcOffset] = byte{0x67};
    auto applied = fix.module;
    REQUIRE(ApplyFieldPlacement(fix.Placement(), applied, cand));
    CHECK((applied == cand && applied[kActorOffset + 3] == byte{0xAA} && applied[kTerminatorOffset] == byte{0xFF}));

    auto rejects = [&](const Bytes& bad) {
        auto t = fix.module;
        CHECK_FALSE(ApplyFieldPlacement(fix.Placement(), t, bad));
        CHECK(t == fix.module);
    };
    for (usize o : {usize{0x20}, kActorOffset + 10, kModuleOffsetSetup + 1, kTerminatorOffset, kModuleBytes - 1}) {
        auto b = fix.module;
        b[o] ^= byte{1};
        rejects(b);
    }
    for (u16 sc : {u16{3}, u16{4}}) {
        auto b = fix.module;
        PutBe16(b, kActorOffset + 1, sc);
        rejects(b);
    }
    for (const auto& [o, v] : std::array<std::pair<usize, u8>, 6>{{{kActorOffset, 0x08},
                                                                   {kActorOffset, 0x12},
                                                                   {kPropOffset, 0xE1},
                                                                   {kActorOffset + 7, 8},
                                                                   {kActorOffset + 6, 2},
                                                                   {kPropOffset + 3, 8}}}) {
        auto b = fix.module;
        b[o] = static_cast<byte>(v);
        rejects(b);
    }
    rejects(Bytes(fix.module.begin(), fix.module.end() - 1));
    auto longer = fix.module;
    longer.push_back(byte{0});
    rejects(longer);
    for (const auto& pos : std::array<std::array<u8, 4>, 4>{{{0, 7, 1, 2}, {1, 6, 1, 2}, {1, 1, 1, 4}, {1, 1, 0, 5}}}) {
        auto ok = fix.module;
        PutBytes(ok, kActorOffset + 6, {pos[0], pos[1], pos[2], pos[3]});
        auto t = fix.module;
        CHECK(ApplyFieldPlacement(fix.Placement(), t, ok));
    }
    for (const auto& pos : std::array<std::array<u8, 4>, 4>{{{1, 7, 1, 2}, {2, 2, 1, 2}, {1, 1, 1, 5}, {1, 1, 2, 0}}}) {
        auto b = fix.module;
        PutBytes(b, kActorOffset + 6, {pos[0], pos[1], pos[2], pos[3]});
        rejects(b);
    }

    // All 15 actor shapes.
    struct Shape {
        u8 size, pos;
        bool scene, facing;
    };
    constexpr std::array<Shape, 15> kShapes{{{17, 6, true, true},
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
    PutLe32(mod, 0, kFirstAreaModule + 3);
    PutLe32(mod, kModuleOffsetLoad, kProgram + 0x10);
    std::array<usize, 15> offs{};
    usize at = 0x10;
    for (usize t = 0; t < 15; ++t) {
        offs[t] = at;
        mod[at] = static_cast<byte>((t << 4u) | 2u);
        if (kShapes[t].pos != 0) {
            if (kShapes[t].scene) PutBe16(mod, at + 1, 1);
            PutBytes(mod, at + kShapes[t].pos, {0, 1, 0, 1});
        }
        for (usize i = 1; i < kShapes[t].size; ++i)
            if ((kShapes[t].pos == 0 || i < kShapes[t].pos || i >= usize{kShapes[t].pos} + 4u) &&
                (!kShapes[t].scene || (i != 1 && i != 2)))
                mod[at + i] = static_cast<byte>(0x40u + static_cast<u32>(t + i));
        at += kShapes[t].size;
    }
    mod[at] = byte{0xFF};
    const FieldPlacement fld{3, 8, 6, scenes, exe};
    for (usize t = 0; t < 15; ++t) {
        auto c = mod;
        const usize p = kShapes[t].pos;
        if (p != 0) {
            if (kShapes[t].facing) c[offs[t]] = static_cast<byte>((t << 4u) | 3u);
            if (kShapes[t].scene) PutBe16(c, offs[t] + 1, 2);
            PutBytes(c, offs[t] + p, {1, 2, 0, 3});
        }
        auto ap = mod;
        CHECK((ApplyFieldPlacement(fld, ap, c) && ap == c));
        auto dmg = c;
        dmg[offs[t] + kShapes[t].size - 1] ^= byte{1};
        auto rj = mod;
        CHECK_FALSE(ApplyFieldPlacement(fld, rj, dmg));
    }

    // Exe/scene/dim bounds + canonical paths/entries.
    for (u32 lp :
         {kProgram + 0x41u, kProgram + u32{kModuleOffsetLoad}, kProgram + 2u, kProgram + 0x1FEu, kProgram - 4u}) {
        auto m = fix.module;
        PutLe32(m, kModuleOffsetLoad, lp);
        auto t = m;
        CHECK_FALSE(ApplyFieldPlacement(fix.Placement(), t, m));
    }
    auto bad_exe = fix.executable;
    bad_exe[0] ^= byte{1};
    {
        auto fp = fix.Placement();
        fp.executable = bad_exe;
        auto t = fix.module;
        CHECK_FALSE(ApplyFieldPlacement(fp, t, fix.module));
    }
    for (const auto& [w, h] : {std::pair<u8, u8>{0, 6}, std::pair<u8, u8>{8, 0}}) {
        auto fp = fix.Placement();
        fp.width = w;
        fp.height = h;
        auto t = fix.module;
        CHECK_FALSE(ApplyFieldPlacement(fp, t, fix.module));
    }
    Bytes empty_sc(4);
    PutLe32(empty_sc, 0, 0);
    {
        auto t = fix.module;
        CHECK(ApplyFieldPlacement({3, 8, 6, empty_sc, fix.executable}, t, fix.module));
    }
    {
        auto t = fix.module;
        CHECK_FALSE(ApplyFieldPlacement({200, 8, 6, fix.scenes, fix.executable}, t, fix.module));
    }

    for (const auto& [p, exp] : std::array<std::pair<const char*, u32>, 6>{{{"bin/world00/area000.emi", 0},
                                                                            {"bin/world00/area037.emi", 37},
                                                                            {"bin/world01/area038.emi", 38},
                                                                            {"bin/world02/area113.emi", 113},
                                                                            {"bin/world03/area151.emi", 151},
                                                                            {"bin/world04/area199.emi", 199}}}) {
        u32 a = 999;
        CHECK((CanonicalFieldArea(p, a) && a == exp));
    }
    for (const auto* bad : {"bin/world01/area001.emi", "bin/world00/area200.emi", "BIN/WORLD00/AREA001.EMI",
                            "bin/world00/area038.emi", "bin/world00/area001.emi;"}) {
        u32 a = 42;
        CHECK((!CanonicalFieldArea(bad, a) && a == 42));
    }
    EmiArchive arch;
    arch.entries = {{0, 0, kUsaAddresses.map, 0, 0, 0, Bytes(105), {}},
                    {0, 0, kUsaAddresses.cells, 0, 0, 0, Bytes(5000, byte{1}), {}},
                    {0, 0, kUsaAddresses.actors, 0, 0, 0, fix.scenes, {}},
                    {0, 0, kUsaAddresses.modules[6], 0, 0, 0, fix.module, {}}};
    FieldArchiveEntries entries;
    CHECK((CanonicalFieldEntries(arch, 3, entries) && !CanonicalFieldEntries(arch, 2, entries) &&
           !CanonicalFieldEntries(arch, 200, entries)));
    for (usize i = 0; i < arch.entries.size(); ++i) {
        auto dup = arch;
        dup.entries.push_back(dup.entries[i]);
        CHECK_FALSE(CanonicalFieldEntries(dup, 3, entries));
        auto miss = arch;
        miss.entries.erase(miss.entries.begin() + static_cast<isize>(i));
        CHECK_FALSE(CanonicalFieldEntries(miss, 3, entries));
        auto mis = arch;
        mis.entries[i].file_type = 1;
        CHECK_FALSE(CanonicalFieldEntries(mis, 3, entries));
    }
}

TEST_CASE("Field exits validate destination copies, invalid rows, malformed tables, and retail corpus") {
    const auto f = MakeRows({kDirectA, kDirectB, kConditional});
    CHECK(ValidExit(f, f.module));
    auto cand = f.module;
    CopyRow(f.module, cand, 0, 1);
    CHECK(ValidExit(f, cand));
    auto swapped = cand;
    CopyRow(f.module, swapped, 1, 0);
    CHECK(ValidExit(f, swapped));
    for (usize o : {usize{0}, usize{1}, usize{8}, usize{9}, usize{11}}) {
        auto b = f.module;
        b[RowAt(0) + o] ^= byte{1};
        CHECK_FALSE(ValidExit(f, b));
    }
    for (usize o : {usize{0}, usize{40}, f.setup - 1}) {
        auto b = f.module;
        b[o] ^= byte{1};
        CHECK_FALSE(ValidExit(f, b));
    }
    for (usize o : {usize{0}, kTablePointer, usize{0x24}, usize{0x28}, kTableCount}) {
        auto b = f.module;
        b[f.load + o] ^= byte{1};
        CHECK_FALSE(ValidExit(f, b));
    }
    auto b99 = f.module;
    b99[RowAt(0) + 2] = byte{99};
    CHECK_FALSE(ValidExit(f, b99));

    constexpr std::array<std::array<u8, 12>, 9> kBadRows{{{0, 0, 2, 0, 0, 1, 0, 1, 2, 1, 1, 0},
                                                          {0, 0, 2, 0, 0, 1, 0, 1, 0, 0, 1, 0},
                                                          {2, 0, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},
                                                          {0, 2, 2, 0, 0, 1, 0, 1, 0, 1, 1, 0},
                                                          {0, 0, 2, 0, 0, 1, 0, 1, 0, 3, 1, 0},
                                                          {0, 0, 2, 0, 0, 1, 0, 1, 0, 1, 8, 0},
                                                          {0, 0, 200, 0, 0, 1, 0, 1, 0, 1, 1, 0},
                                                          {0, 0, 0, 0, 128, 1, 0, 2, 0, 1, 1, 0},
                                                          {0, 0, 2, 0, 1, 0, 0, 1, 0, 1, 1, 0}}};
    for (const auto& row : kBadRows) {
        const auto inv = MakeRows({kDirectA, kDirectB, row});
        auto c1 = inv.module;
        auto c2 = inv.module;
        auto c3 = inv.module;
        CopyRow(inv.module, c1, 2, 1);
        CopyRow(inv.module, c2, 0, 2);
        CopyRow(inv.module, c3, 0, 1);
        CHECK((ValidExit(inv, inv.module) && !ValidExit(inv, c1) && !ValidExit(inv, c2) && ValidExit(inv, c3)));
    }
    for (u32 addr : {kProgram - 4u, kProgram + static_cast<u32>(f.module.size()), kProgram + 6u, kProgram,
                     kProgram + static_cast<u32>(f.setup)}) {
        auto alt = MakeRows({kDirectA, kDirectB, kConditional});
        PutLe32(alt.module, alt.load + kTablePointer, addr);
        auto b = alt.module;
        b[0] ^= byte{1};
        CHECK_FALSE(ValidExit(alt, b));
    }
    for (usize bs : {usize{0}, usize{3}, usize{6}, f.load})
        CHECK_FALSE(ValidExitChanges(f.module, f.module, bs, f.load, f.width, f.height));

    if (const auto disc_path = fixtures::GetEnvOpt("BOF3_DISC")) {
        DiscSource disc;
        REQUIRE(disc.Open(*disc_path).has_value());
        const auto exe = disc.ReadFile("slus_004.22");
        REQUIRE(exe.has_value());
        for (u32 area = 0; area < kAreas; ++area) {
            char p[64];
            std::snprintf(p, sizeof(p), "bin/world%02u/area%03u.emi", std::min(area / 38u, 4u), area);
            const auto archive = ParseEmi(*disc.ReadFile(p));
            const EmiEntry* me = nullptr;
            const EmiEntry* mape = nullptr;
            for (const auto& e : archive.entries) {
                if (e.file_type == 0 && e.ram_ptr == kProgram) me = &e;
                if (e.file_type == 0 && e.ram_ptr == kUsaAddresses.map) mape = &e;
            }
            REQUIRE((me && mape));
            const auto map = ParseArea(mape->payload);
            const u32 base = LoadLe<u32>(exe->data() + 0x18);
            const u32 load_addr = LoadLe<u32>(exe->data() + kSectorSize + (kAreaLoads - base) + area * 4);
            const usize load = load_addr - kProgram;
            const usize setup = LoadLe<u32>(me->payload.data() + load) - kProgram;
            REQUIRE(ValidExitChanges(me->payload, me->payload, setup, load, map.Layout().width, map.Layout().height));
        }
    }
}

TEST_CASE("Field map patch and animation validate round-trips, descriptors, show steps, and retail scripts") {
    const auto f = MakeMapPatchFixture(true);
    const auto no_h = MakeMapPatchFixture(false);
    const auto& orig = f.bytes;
    CHECK((EncodeArea(ParseArea(orig)) == orig && EncodeArea(ParseArea(no_h.bytes)) == no_h.bytes &&
           ValidFieldMap(orig, orig)));
    auto edit = orig;
    edit[f.corners] = byte{0x7f};
    edit[f.heights] = byte{0x80};
    CHECK(ValidFieldMap(orig, edit));
    for (u8 c :
         std::array<u8, 12>{0x00u, 0x10u, 0x20u, 0x2fu, 0x55u, 0x7fu, 0x88u, 0xa0u, 0xafu, 0xb8u, 0xc0u, 0xfdu}) {
        auto m = orig;
        m[f.codes + 1] = static_cast<byte>(c);
        CHECK(ValidFieldMap(orig, m));
    }
    for (u8 c : std::array<u8, 10>{0x01u, 0x12u, 0x40u, 0x56u, 0x89u, 0xa5u, 0xb9u, 0xc1u, 0xfeu, 0xffu}) {
        auto m = orig;
        m[f.codes] = static_cast<byte>(c);
        CHECK_FALSE(ValidFieldMap(orig, m));
    }
    for (const auto& [i, w] : std::array<std::pair<usize, u32>, 6>{
             {{0, 0x30000042u}, {1, 0x00000100u}, {3, 0x10000100u}, {4, 0x0abc0800u}, {6, 0x100f0801u}, {7, 0u}}}) {
        auto m = orig;
        PutLe32(m, f.descs + 4 * i, w);
        CHECK(ValidFieldMap(orig, m));
    }
    for (const auto& [i, w] : std::array<std::pair<usize, u32>, 6>{{{0, 0x00000102u},
                                                                    {1, 0x10000101u},
                                                                    {2, 0x20000100u},
                                                                    {4, 0x10000802u},
                                                                    {6, 0x30000701u},
                                                                    {7, 0x000007ffu}}}) {
        auto m = orig;
        PutLe32(m, f.descs + 4 * i, w);
        CHECK_FALSE(ValidFieldMap(orig, m));
    }
    for (u16 v : {u16{0}, u16{7}}) {
        auto m = orig;
        PutLe16(m, f.grid, v);
        CHECK(ValidFieldMap(orig, m));
    }
    for (u16 v : {u16{8}, u16{0xffff}}) {
        auto m = orig;
        PutLe16(m, f.grid, v);
        CHECK_FALSE(ValidFieldMap(orig, m));
    }
    CHECK_FALSE(ValidFieldMap(orig, no_h.bytes));
    for (usize at : {usize{22}, f.rects[0], f.quads[0] + 7, f.code_pad, f.grid_pad, f.list_a + 3, f.list_b + 4,
                     f.objects, f.cells + 1}) {
        auto m = orig;
        m[at] ^= byte{1};
        CHECK_FALSE(ValidFieldMap(orig, m));
    }

    // Field animation exhaustive byte check + boundaries + retail scripts.
    const auto first = Anim({{5, 0}, {3, 1}, {128, 1}}, {OneCell(16, 32), {}}, {byte{}});
    const auto src = AnimTable(
        {AnimSection({first, Anim({}, {})}, {0, 1, 0}), AnimSection({Anim({{4, 0}, {4, 1}}, {{}}, {byte{}})}, {0})});
    REQUIRE(src.size() == 48);
    auto cand = src;
    for (usize off = 0; off < src.size(); ++off) {
        const bool delay = off == 16 || off == 18 || off == 40;
        const bool pose = off == 17 || off == 19;
        for (u32 v = 0; v < 256; ++v) {
            cand[off] = static_cast<byte>(v);
            REQUIRE(ValidFieldAnimation(src, cand) == (src[off] == cand[off] || (delay && v < 128) || (pose && v < 2)));
        }
        cand[off] = src[off];
    }
    const Bytes largest = OneAnimRecord({{0, 0}}, {OneCell(0)});
    CHECK(ValidFieldAnimation(OneAnimRecord({{0, 0}}, {OneCell(0)}, Bytes(65536 - largest.size(), byte{0})),
                              OneAnimRecord({{127, 0}}, {OneCell(0)}, Bytes(65536 - largest.size(), byte{0}))));
    const Bytes over = OneAnimRecord({{0, 0}}, {OneCell(0)}, Bytes(65537 - largest.size(), byte{0}));
    CHECK_FALSE(ValidFieldAnimation(over, over));
    CHECK_FALSE(ValidFieldAnimation({}, {}));

    if (const auto disc_path = fixtures::GetEnvOpt("BOF3_DISC")) {
        DiscCueReader disc;
        REQUIRE(disc.Open(*disc_path).has_value());
        usize recs = 0;
        usize steps = 0;
        for (u32 area = 0; area < kAreas; ++area) {
            char p[64];
            std::snprintf(p, sizeof(p), "bin/world%02u/area%03u.emi", std::min(area / 38u, 4u), area);
            const auto raw_area = disc.ReadFile(p);
            const auto emi = ParseEmi(*raw_area);
            for (const auto& e : emi.entries) {
                if (e.file_type != 0 || e.ram_ptr != kUsaAddresses.area_script) continue;
                CHECK(ValidFieldAnimation(e.payload, e.payload));
                const auto script = ParseScript(e.payload);
                for (const auto& pt : script.Sections())
                    for (const auto& r : pt.records) {
                        ++recs;
                        if (r) steps += r->steps.size();
                    }
            }
        }
        CHECK((recs == 13487 && steps == 65816));
    }
}

TEST_CASE("Cooked decoders, DecodeRoute OOB safety, ReadFileShared, IndexStreams, and semantic_vfs") {
    Bytes bad_area(16u, byte{0});
    PutLe32(bad_area, 0, 16u * 1024u * 1024u - 1u);
    CHECK_FALSE(DecodeFieldMap(bad_area).has_value());
    Bytes bad_cat(8u, byte{0});
    PutLe32(bad_cat, 0, 10u * 1024u * 1024u);
    GameContent gc{};
    CHECK_FALSE(DecodeCookedCatalog(bad_cat, gc).has_value());
    Bytes bad_img(9u, byte{0});
    PutLe32(bad_img, 1, 1024u * 1024u);
    CHECK_FALSE(DecodeRenderImageTable(bad_img).has_value());
    bad_img[0] = byte{1};
    CHECK_FALSE(DecodeRenderImageTable(bad_img).has_value());
    Bytes bad_sh(12u, byte{0});
    PutLe32(bad_sh, 0, 2000u);
    PutLe32(bad_sh, 4, 1000u);
    std::vector<BattleAnimation> ba;
    CHECK_FALSE(DecodeBattleAnimationShard(bad_sh, ba).has_value());
    FieldMap valid{};
    valid.area_id = "area024";
    valid.display_name = "Dauna Mine";
    valid.width = 2u;
    valid.height = 2u;
    const auto dec = DecodeFieldMap(EncodeFieldMap(valid));
    CHECK((dec.has_value() && dec->area_id == "area024" && dec->width == 2u));

    Placement npc{};
    npc.position = Vec2{4.0f, 4.0f};
    Bytes mod(64u, byte{0});
    Bytes exe(64u, byte{0});
    Bytes row(20u, byte{0});
    Bytes hdr(32u, byte{0});
    DecodeRoute(npc, Bytes(8u), mod, Bytes(8u), exe);
    CHECK(npc.waypoints.empty());
    row[0] = byte{0x20};
    row[11] = byte{1};
    PutLe32(hdr, 16, 0x1000u);
    DecodeRoute(npc, row, mod, hdr, exe);
    CHECK(npc.waypoints.empty());
    PutLe32(hdr, 16, kProgram + 8u);
    PutLe32(mod, 8, kProgram + 16u);
    mod[16] = byte{0x11};
    mod[17] = byte{0xFF};
    CHECK_THROWS(DecodeRoute(npc, row, mod, hdr, exe));

    const fixtures::TemporaryDirectory temp;
    WriteTextFile(temp.Path() / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\r\n");
    WriteTextFile(temp.Path() / "SLUS_004.22", "PS-X EXE");
    WriteTextFile(temp.Path() / "bin/area001.emi", "payload-bytes-0123456789");
    auto mk_sec = [](u8 ch, u8 sub, u8 cod) {
        Bytes s(bof3::assets::codecs::xa::kSectorBytes, byte{0});
        s[0] = s[4] = byte{1};
        s[1] = s[5] = static_cast<byte>(ch);
        s[2] = s[6] = static_cast<byte>(sub);
        s[3] = s[7] = static_cast<byte>(cod);
        return s;
    };
    Bytes mv_b;
    Bytes au_b;
    const auto vsec = mk_sec(0, 2, 0);
    const auto c1 = mk_sec(1, 4, 1);
    const auto c3 = mk_sec(3, 4, 1);
    const auto c99 = mk_sec(99, 4, 1);
    for (usize s = 0; s < 120u; ++s) {
        mv_b.insert(mv_b.end(), vsec.begin(), vsec.end());
        const auto& even_or_odd = (s % 2u == 0u) ? c1 : c3;
        const auto& src = (s == 100u) ? c99 : even_or_odd;
        au_b.insert(au_b.end(), src.begin(), src.end());
    }
    WriteBinaryFile(temp.Path() / "logo/movie.str", mv_b);
    WriteBinaryFile(temp.Path() / "bin/sce_xa/audio.str", au_b);
    DiscSource disc{};
    REQUIRE(disc.Open(temp.Path().string()).has_value());
    const auto f1 = disc.ReadFileShared("bin/area001.emi");
    const auto f2 = disc.ReadFileShared("BIN/AREA001.EMI");
    CHECK((f1 && f2 && f1->get() == f2->get() && (*f1)->size() == 24u && disc.CacheStats().hits >= 1u));
    std::vector<Track> tracks;
    IndexStreams(disc, tracks);
    auto has_tr = [&](StrView p, TrackKind k, u32 idx) {
        return std::ranges::any_of(tracks, [&](const Track& t) {
            return t.path == p && t.kind == k && (k == TrackKind::Movie || t.index == idx);
        });
    };
    CHECK((has_tr("logo/movie.str", TrackKind::Movie, 0) && has_tr("bin/sce_xa/audio.str", TrackKind::Xa, 1) &&
           has_tr("bin/sce_xa/audio.str", TrackKind::Xa, 3) && !has_tr("bin/sce_xa/audio.str", TrackKind::Xa, 99)));

    // semantic_vfs texture/movie fallback + raw virtual_emi isolation.
    static constexpr u8 kPng[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0,    0,    0,    0x0D, 0x49, 0x48,
                                  0x44, 0x52, 0,    0,    0,    1,    0,    0,    0,    1,    8,    6,    0,    0,
                                  0,    0x1F, 0x15, 0xC4, 0x89, 0,    0,    0,    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78,
                                  0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0,    5,    0,    1,    0xFF, 0x89, 0x99,
                                  0x3D, 0x1D, 0,    0,    0,    0,    0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    auto sem = io::MakeMemoryMount(
        {{"assets/textures/title_mural.png",
          Bytes{reinterpret_cast<const byte*>(kPng), reinterpret_cast<const byte*>(kPng) + sizeof(kPng)}},
         {"assets/movies/opening.webm", ToBytes("WEBM_OPENING")}});
    core::SemanticVfs svfs;
    (void)svfs.AddMount(*sem, 10, "pack.hd");
    bool fb_called = false;
    auto fb = [&] {
        fb_called = true;
        sim::RenderImage img{};
        img.width = 2u;
        img.height = 1u;
        img.rgba = {byte{0x10}, byte{0x20}, byte{0x30}, byte{0xFF}, byte{0x40}, byte{0x50}, byte{0x60}, byte{0xFF}};
        return img;
    };
    const auto hd = LoadSemanticTextureOrFallback(&svfs, "title_mural", fb);
    CHECK((!fb_called && hd.width == 1u && hd.rgba[0] == byte{0xFF}));
    const auto ret = LoadSemanticTextureOrFallback(&svfs, "unreplaced_tim", fb);
    CHECK((fb_called && ret.width == 2u && ret.rgba[0] == byte{0x10}));
    const auto mv_av1 = ResolveMovieAsset(&svfs, "opening", disc, "logo/movie.str", {.av1_capable = true});
    const auto mv_str = ResolveMovieAsset(&svfs, "opening", disc, "logo/movie.str", {.av1_capable = false});
    CHECK((mv_av1 && mv_av1->kind == ResolvedMovieAsset::SourceKind::SemanticWebm && mv_str &&
           mv_str->kind == ResolvedMovieAsset::SourceKind::RetailStr));
    const auto base_arch = ParseEmi(MakeAreaFixture().archive);
    const auto res_emi = ResolvePolicyVirtualEmi(base_arch, svfs.BuildVfs(), "bin/world00/area001.emi");
    CHECK((res_emi && res_emi->overlay_bytes == 0u &&
           res_emi->archive.entries[0].payload == base_arch.entries[0].payload));
}
