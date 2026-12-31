#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/animation.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/cells.hpp>
#include <bof3/assets/formats/cues.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/memcard.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/module.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/reserve.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/formats/sep.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/str.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <bof3/assets/formats/xa.hpp>
#include <content/localization/text.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef OPENBOF_GOLDEN_DIR_ENV
constexpr const char* kConfiguredGoldenDirEnv = OPENBOF_GOLDEN_DIR_ENV;
#else
constexpr const char* kConfiguredGoldenDirEnv = "OPENBOF_GOLDEN_DIR";
#endif

namespace {

using namespace bof3::assets::formats;
using core::i32;
using core::isize;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using std::byte;

constexpr usize kShopStart = 0x34a8c, kShopLast = kShopStart + 39 * 23, kShopEnd = kShopLast + 23;

void Require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

template <class Error = std::runtime_error, class Op> void Reject(Op op, std::string_view needle = {}) {
    try {
        op();
    } catch (const Error& e) {
        if (!needle.empty())
            Require(std::string_view(e.what()).find(needle) != std::string_view::npos, "unexpected diagnostic");
        return;
    }
    throw std::runtime_error("accepted malformed input");
}

std::expected<std::vector<byte>, io::VfsError> ReadAsset(const io::Vfs& files, std::string_view path, usize limit) {
    auto src = files.Open(path);
    if (!src) return std::unexpected(src.error());
    const auto sz = (*src)->size();
    std::vector<byte> bytes;
    if (sz > limit || sz > bytes.max_size()) return std::unexpected(io::VfsError::TooLarge);
    bytes.resize(static_cast<usize>(sz));
    if (!io::ReadExact(**src, 0, bytes)) return std::unexpected(io::VfsError::Io);
    return bytes;
}

struct Disc {
    io::Vfs files;
    std::string prefix;
    explicit Disc(const std::string& root) {
        auto m = platform::MakeDirectoryMount(root);
        Require(m.has_value(), "cannot mount BOF3_DISC_DIR");
        files.Add(*m);
        if (files.List("bin")) prefix = "bin/";
    }
    std::vector<byte> Read(const std::string& p) const {
        auto b = ReadAsset(files, prefix + p, 64 * 1024 * 1024);
        if (!b) throw std::runtime_error("cannot read " + p);
        return std::move(*b);
    }
    void Collect(std::vector<std::string>& out, const std::string& dir = {}) const {
        auto entries = files.List(prefix + dir);
        if (!entries) throw std::runtime_error("cannot list " + dir);
        for (const auto& e : *entries) {
            auto p = dir + e.name;
            if (e.directory)
                Collect(out, p + "/");
            else if (p.ends_with(".emi"))
                out.push_back(p);
        }
    }
};

std::optional<std::string> DiscDir() {
    return fixtures::GetEnvOpt("BOF3_DISC_DIR");
}
std::optional<std::string> GoldenDir() {
    if (auto p = fixtures::GetEnvOpt("OPENBOF_GOLDEN_DIR")) return p;
    return fixtures::GetEnvOpt(kConfiguredGoldenDirEnv);
}
const Disc& OpenDisc() {
    static const Disc d(*DiscDir());
    return d;
}

template <class Check> void Archives(const Disc& bin, Check check) {
    std::vector<std::string> paths;
    bin.Collect(paths);
    Require(paths.size() == 880, "expected 880 USA archives");
    usize count = 0;
    for (const auto& p : paths) {
        auto bytes = bin.Read(p);
        auto archive = ParseEmi(bytes);
        count += archive.entries.size();
        if (check(archive)) Require(EncodeEmi(archive) == bytes, "archive bytes changed");
    }
    Require(count == 6344, "expected 6344 USA archive entries");
}

template <class Def, class Inspect>
void Entries(const Disc& bin, std::string_view id, usize expected, Inspect inspect) {
    const auto& fmt = FindFormat(id, "usa", 1, Formats());
    usize count = 0;
    Archives(bin, [&](EmiArchive& a) {
        const auto before = count;
        for (auto& e : a.entries) {
            Input in{e.payload, e.file_type, e.ram_ptr};
            if (!fmt.probe(in)) continue;
            auto dec = fmt.decode(in);
            inspect(std::any_cast<const Def&>(dec));
            e.payload = fmt.encode(dec);
            ++count;
        }
        return before != count;
    });
    Require(count == expected, "unexpected entry count");
}

std::vector<byte> SpriteFixture() {
    std::vector<byte> b(125);
    b[0] = byte{16};
    b[4] = byte{32};
    b[8] = byte{100};
    b[12] = byte{116};
    b[16] = byte{4};
    b[20] = b[22] = byte{1};
    b[29] = byte{0xef};
    b[32] = byte{4};
    b[99] = byte{0x80};
    b[100] = byte{2};
    b[102] = b[103] = byte{1};
    b[104] = byte{3};
    b[106] = byte{2};
    b[108] = byte{1};
    b[110] = byte{0xfe};
    b[115] = byte{0xde};
    b[118] = byte{1};
    b[119] = byte{0xfa};
    return b;
}

EmiArchive SyntheticEmi() {
    EmiArchive a;
    a.version = 0x76543210;
    a.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    a.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 2 * kEmiTocEntrySize, byte{0xd7});
    a.trailing_padding.assign(kEmiSectorSize, byte{0xa5});
    EmiEntry e1{0, 0, 0x80100100, 0x00636261, 0x1234, 0xa100, {byte{'a'}, byte{'b'}, byte{'c'}}, {}};
    e1.padding.assign(kEmiSectorSize - e1.payload.size(), byte{0x31});
    EmiEntry e2{0, 0, 0x80200200, 0x67666564, 0x4321, 0xa101, {byte{'d'}, byte{'e'}, byte{'f'}, byte{'g'}, byte{'h'}},
                {}};
    e2.padding.assign(kEmiSectorSize - e2.payload.size(), byte{0x32});
    a.entries = {std::move(e1), std::move(e2)};
    return a;
}

std::vector<byte> SheetBody(u32 count, std::vector<byte> tokens) {
    std::vector<byte> body;
    core::AppendLe(body, count);
    body.insert(body.end(), tokens.begin(), tokens.end());
    return body;
}

std::vector<u8> DecodeSheet(const std::vector<byte>& body, u16 ww, u16 h, u32 st) {
    return DecodeSpriteSheet(SpriteSheet{ww, h, st, body});
}

} // namespace

TEST_CASE("bof3_retail_emi") {
    auto orig = EncodeEmi(SyntheticEmi());
    orig[kEmiHeaderSize + kEmiTocEntrySize + 8] = byte{0xfa};
    const auto parsed = ParseEmi(orig);
    Require(parsed.version == 0x76543210 && parsed.entries.size() == 2 && parsed.entries[0].offset == kEmiSectorSize &&
                parsed.entries[1].offset == 2 * kEmiSectorSize && parsed.entries[0].table_unknown == 0xa100 &&
                parsed.header_padding.front() == byte{0xd7} && parsed.entries[0].padding.front() == byte{0x31} &&
                parsed.trailing_padding.front() == byte{0xa5} && EncodeEmi(parsed) == orig,
            "EMI round-trip");

    const std::vector<byte> repl{byte{'X'}, byte{'Y'}, byte{'Z'}};
    auto exp = orig;
    for (usize i = 0; i < repl.size(); ++i) exp[kEmiSectorSize + i] = repl[i];
    exp[kEmiHeaderSize + 8] = byte{'X'};
    exp[kEmiHeaderSize + 9] = byte{'Y'};
    exp[kEmiHeaderSize + 10] = byte{'Z'};
    exp[kEmiHeaderSize + 11] = byte{0};
    const EmiReplacement same{0, repl};
    Require(RebuildEmi(orig, std::span(&same, 1)) == exp, "same-length edit");

    std::vector<byte> larger(kEmiSectorSize + 2, byte{0x44});
    const EmiReplacement grow{0, larger};
    const EmiRelocation reloc{1, 0x80400400};
    const auto resized = ParseEmi(RebuildEmi(orig, std::span(&grow, 1), std::span(&reloc, 1)));
    Require(resized.entries[0].size == larger.size() && resized.entries[1].offset == 3 * kEmiSectorSize &&
                resized.entries[1].ram_ptr == reloc.ram_ptr && resized.entries[0].first_word == 0x44444444,
            "resized rebuild");

    auto bad = orig;
    bad[8] = byte{0};
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "bad magic");
    bad = orig;
    bad[0] = bad[1] = bad[2] = byte{0xff};
    bad[3] = byte{0x7f};
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "entry table");
    bad = orig;
    bad.pop_back();
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "sector aligned");
    const EmiReplacement oor{2, repl};
    const EmiReplacement dup[] = {{0, repl}, {0, repl}};
    Reject<std::exception>([&] { (void)RebuildEmi(orig, std::span(&oor, 1)); }, "out of range");
    Reject<std::exception>([&] { (void)RebuildEmi(orig, dup); }, "multiple replacements");
}

TEST_CASE("bof3_retail_abilities_shops_actors_encounters") {
    std::vector bytes(22, byte{0xfa});
    bytes[14] = byte{3};
    bytes[15] = byte{7};
    auto ab = ParseAbilities(bytes, 1, 1);
    auto ab_rows = ab.rows;
    Require(ab_rows[0].type == 3 && ab_rows[0].cost == 7, "ability offsets");
    ab_rows[0].cost = 8;
    bytes[15] = byte{8};
    Require(EncodeAbilities({ab_rows, ab.prefix, ab.suffix}) == bytes, "ability residue");
    Reject([&] { ParseAbilities(bytes, 3, 1); });
    Reject([&] { ParseAbilities(bytes, usize(-1), 1); });
    Reject([&] { EncodeAbilities({std::vector<Ability>(257), {}, {}}); });

    ShopProfile small{1, 1, {1, 0, 0, 0, 0}};
    std::vector<byte> single(25);
    single[1] = byte{1};
    single.back() = byte{0xab};
    const auto st = ParseShops(single, small);
    auto rebuilt = single;
    rebuilt[1] = byte{};
    EncodeShops(st, rebuilt);
    Require(rebuilt == single, "profile bounds");
    single[3] = byte{1};
    Reject([&] { ParseShops(single, small); });
    auto edited = st.GetRows();
    edited.front().slots.front().index = 1;
    Reject([&] { (void)ShopTable(edited, small); });
    small.category_sizes[0] = 2;
    EncodeShops(ShopTable(edited, small), rebuilt);
    Require(rebuilt == single, "larger item table");
    Reject([&] { ParseShops(single, {0, 41, {}}); });
    Reject([&] { ParseShops(single, {0, 1, {257}}); });
    Reject([&] { ParseShops(single, {usize(-1), 1, {}}); });

    std::vector<byte> pl(kShopEnd + 9, byte{0xac});
    for (usize i = kShopStart; i < kShopEnd; i += 23) pl[i] = byte{0};
    pl[kShopStart + 1] = byte{0xff};
    pl[kShopLast] = byte{11};
    for (i32 i = 0; i < 11; ++i) {
        pl[kShopLast + 1 + 2 * i] = byte{4};
        pl[kShopLast + 2 + 2 * i] = byte{15};
    }
    const auto shops = ParseShops(pl);
    Require(shops.GetRows()[0].slots[0].category == ShopCategory::Empty &&
                shops.GetRows()[39].slots[10].category == ShopCategory::Vital,
            "shops");
    auto out = pl;
    std::fill(out.begin() + kShopStart, out.begin() + kShopEnd, byte{});
    EncodeShops(shops, out);
    Require(out == pl, "shop round-trip");
    Reject([&] { ParseShops(std::span(out).first(kShopEnd - 1)); });
    Reject([&] { EncodeShops(shops, std::span(out).first(kShopEnd - 1)); });
    out[kShopLast] = byte{12};
    Reject([&] { ParseShops(out); });
    out[kShopLast] = byte{11};
    for (auto cat : {5, 255}) {
        out[kShopLast + 1] = static_cast<byte>(cat);
        Reject([&] { ParseShops(out); });
    }
    auto rows = shops.GetRows();
    constexpr std::array<u8, 5> kLim{92, 83, 68, 52, 16};
    for (usize i = 0; i < kLim.size(); ++i) {
        auto& s = rows.back().slots.back();
        s = {static_cast<ShopCategory>(i), kLim[i]};
        Reject([&] { (void)ShopTable(rows); });
        --s.index;
        EncodeShops(ShopTable(rows), out);
        out[kShopEnd - 1] = byte{kLim[i]};
        Reject([&] { ParseShops(out); });
    }

    std::vector abytes{byte{1}, byte{},     byte{},  byte{},  byte{3}, byte{1},
                       byte{4}, byte{0xaf}, byte{7}, byte{8}, byte{9}, byte{2}};
    auto atable = ParseActors(abytes);
    Require(atable.actors[0].id == 259 && atable.actors[0].clut_select == 0xaf04 &&
                atable.actors[0].script_section == 2 && EncodeActors(atable) == abytes,
            "actors");
    atable.ValidateSections(3);
    Reject([&] { atable.ValidateSections(2); });
    Reject([&] { ParseActors(std::span(abytes).first(11)); });
    Reject([&] { EncodeActors({std::vector<ActorDefinition>(256)}); });
    abytes.resize(4 + 8 * 256);
    abytes[0] = byte{};
    abytes[1] = byte{1};
    Reject([&] { ParseActors(abytes); });

    std::vector<byte> enc(0x489);
    constexpr u32 kLast = 72 + 7 * 136;
    enc[0] = byte{7};
    enc[1] = byte{255};
    enc[kLast + 33] = byte{1};
    enc[kLast + 47] = byte{0xca};
    enc[kLast + 115] = byte{0xab};
    enc[kLast + 128] = byte{7};
    enc[kLast + 135] = byte{0xcd};
    enc.back() = byte{0xab};
    auto block = ParseEncounters(enc);
    const auto& en = block.enemies.back();
    Require(en.hp == 256 && en.actions[3].skills[7] == 0xab && en.steal.flags == 0xca && EncodeEncounters(block) == enc,
            "encounters");
    auto erows = block.encounters;
    erows[0].enemies[1] = 8;
    Reject([&] { EncodeEncounters({erows, block.enemies, {}}); });
    Reject([&] { ParseEncounters(std::span(enc).first(0x487)); });
    enc[kLast + 128] = byte{8};
    Reject([&] { ParseEncounters(enc); });
    enc[kLast + 128] = byte{7};
    enc[0] = byte{8};
    Reject([&] { ParseEncounters(enc); });
}

TEST_CASE("bof3_retail_animation_script_area_cells_reserve") {
    std::vector anim{byte{1}, byte{2},    byte{},     byte{},  byte{128}, byte{1}, byte{2},   byte{},
                     byte{1}, byte{0x81}, byte{0xfd}, byte{4}, byte{7},   byte{9}, byte{0xaa}};
    const auto& afmt = FindFormat("animation");
    auto stream = afmt.decode({anim});
    const auto& clip = std::any_cast<const AnimationStream&>(stream).clip;
    CHECK((clip.steps[1].target == 1 && clip.frames[0][0].x == -3 && afmt.encode(stream) == anim));
    for (i32 p : {0, 1, 3, 5, 6, 8}) {
        auto b = anim;
        b[p] = byte{255};
        Reject([&] { ParseAnimation(b); });
    }
    auto inv_clip = clip;
    inv_clip.steps[0].target = 1;
    Reject([&] { EncodeAnimation({inv_clip}); });

    std::vector sbytes{byte{8}, byte{},  byte{}, byte{},     byte{22}, byte{},  byte{},  byte{},  byte{6},
                       byte{},  byte{6}, byte{}, byte{14},   byte{},   byte{1}, byte{1}, byte{6}, byte{},
                       byte{2}, byte{},  byte{}, byte{0xfa}, byte{2},  byte{},  byte{},  byte{}};
    const auto scripts = ParseScript(sbytes);
    const auto& f0 = scripts.Sections().front();
    Require(scripts.Sections().size() == 2 && f0.slots[1] == 0 && f0.records.size() == 2 && !f0.records[1] &&
                f0.records[0]->steps[0].delay == 6 && EncodeScript(scripts) == sbytes,
            "script");
    for (i32 p : {0, 4, 8, 10, 12, 14, 17, 18, 22}) {
        auto b = sbytes;
        b[p] = byte{255};
        Reject([&] { ParseScript(b); });
    }
    sbytes[17] = byte{1};
    Require(EncodeScript(ParseScript(sbytes)) == sbytes, "one-past");
    Reject([&] { ParseAnimation(std::span(sbytes).subspan(14, 8)); });
    sbytes[10] = byte{4};
    Reject([&] { ParseScript(sbytes); });

    std::vector<byte> area(105);
    area[0] = area[1] = byte{1};
    area[2] = byte{14};
    area[4] = byte{15};
    area[6] = byte{16};
    for (u32 i = 8; i < 20; i += 2) area[i] = byte{18};
    area[20] = byte{13};
    area[22] = byte{0xee};
    area[32] = byte{18};
    area[34] = byte{20};
    area[40] = byte{21};
    area[36] = byte{22};
    area[42] = byte{26};
    area[48] = byte{255};
    area[53] = area[58] = byte{0xca};
    area[63] = byte{3};
    area[67] = byte{9};
    area[74] = byte{1};
    area[75] = byte{0xff};
    area[90] = byte{3};
    area[94] = byte{2};
    area[99] = byte{0xab};
    area[104] = byte{0x41};
    auto map = ParseArea(area);
    const auto& lay = map.Layout();
    Require(lay.tiles[0].corners[0] == -1 && lay.banks[0].rectangles[0].u == 3 && lay.banks[0].quads[0][0].u == 9 &&
                lay.cells[0].commands[0].operands[0] == 0xab000000 && EncodeArea(map) == area,
            "area");
    for (i32 p : {0, 2, 4, 6, 20, 32, 36, 40, 42, 74, 76, 80, 84, 90, 94, 100}) {
        auto b = area;
        b[p] = byte{33};
        Reject([&] { ParseArea(b); });
    }
    Reject([&] { ParseArea(std::span(area).first(47)); });
    area.push_back(byte{});
    Reject([&] { ParseArea(area); });

    std::vector<byte> cells(5000);
    for (u32 i = 0; i < 256; ++i) cells[i] = static_cast<byte>(i);
    cells.back() = byte{0xf2};
    const auto grid = ParseCells(cells);
    Require(grid.values[9998] == 2 && grid.values.back() == 15 && EncodeCells(grid) == cells, "cells");
    auto vals = grid.values;
    vals[1] = 8;
    cells[0] = byte{0x80};
    Require(EncodeCells({vals}) == cells, "cell edit");
    vals[1] = 16;
    Reject([&] { EncodeCells({vals}); });
    Reject([&] { ParseCells(std::span(cells).first(4999)); });
    cells.push_back(byte{});
    Reject([&] { ParseCells(cells); });

    std::vector<byte> zbuf(5000);
    Input zin{zbuf, 0, 0x80032000};
    const auto& reserve = FindFormat("reserve");
    const auto& cells_fmt = FindFormat("area-cells");
    Require(reserve.probe(zin) && !cells_fmt.probe(zin), "reserve");
    zbuf.back() = byte{1};
    Require(!reserve.probe(zin) && cells_fmt.probe(zin), "cells");
    Reject([&] { reserve.Validate(zin); });
}

TEST_CASE("bof3_retail_audio_messages_module_resources_memcard") {
    std::vector cues{byte{3}, byte{0x85}, byte{0xb2}, byte{0x51}};
    auto ct = ParseCues(cues);
    auto c0 = ct.records[0];
    Require(c0.program == 5 && c0.use_cue_volume && c0.tone == 11 && c0.group == 2 && c0.layers == 2 &&
                c0.voice == 17 && EncodeCues(ct) == cues,
            "cues");
    c0.tone = 16;
    Reject([&] { EncodeCues({{c0}}); });
    Reject([&] { ParseCues(std::vector<byte>(128)); });
    Reject([&] { ParseCues(std::span(cues).first(3)); });
    for (i32 p : {0, 3}) {
        auto b = cues;
        b[p] |= byte{128};
        Reject([&] { ParseCues(b); });
    }

    std::vector<byte> sep{byte{'p'}, byte{'Q'}, byte{'E'}, byte{'S'},  byte{},     byte{},     byte{1}, byte{2},
                          byte{},    byte{48},  byte{7},   byte{0xa1}, byte{0x20}, byte{4},    byte{2}, byte{},
                          byte{},    byte{},    byte{4},   byte{},     byte{0xff}, byte{0x2f}, byte{}};
    auto pkg = ParseSep(sep);
    auto sq = pkg.sequences[0];
    Require(sq.id == 258 && sq.ticks_per_quarter == 48 && sq.microseconds_per_quarter == 500000 &&
                EncodeSep(pkg) == sep,
            "sep");
    for (auto o : {0, 4, 15, 21}) {
        auto b = sep;
        b[o] ^= byte{1};
        Reject([&] { ParseSep(b); });
    }
    sep.push_back(byte{});
    Reject([&] { ParseSep(sep); });
    sq.microseconds_per_quarter = 0x1000000;
    Reject([&] { EncodeSep({{sq}}); });

    std::vector<byte> vh(3104);
    vh[0] = byte{'p'};
    vh[1] = byte{'B'};
    vh[2] = byte{'A'};
    vh[3] = byte{'V'};
    vh[4] = byte{7};
    vh[12] = byte{0x30};
    vh[13] = byte{0x0c};
    vh[18] = vh[20] = vh[22] = byte{1};
    vh[64] = byte{1};
    vh[2100] = byte{2};
    vh[2102] = byte{1};
    vh[2594] = byte{2};
    vh.back() = byte{0xfe};
    auto hdr = ParseVabHeader(vh);
    Require(hdr.blocks[0][0].sample == 1 && EncodeVabHeader(hdr) == vh, "vh");
    std::vector<byte> audio(16);
    audio[0] = byte{0x4c};
    audio[1] = byte{7};
    audio.back() = byte{0xa5};
    auto body = ParseVabBody(audio);
    ValidateBank(hdr, body);
    ValidateBank(hdr, std::span<const byte>{audio});
    ValidateVabBodyBytes(audio);
    Require(EncodeVabBody(body) == audio, "vb");
    Reject([&] { ValidateBank(hdr, VabBody{}); });
    Reject([&] { ValidateBank(hdr, std::span<const byte>{}); });
    for (auto o : {0, 4, 12, 18, 20, 22, 64, 2100, 2594}) {
        auto b = vh;
        b[o] ^= byte{1};
        Reject([&] { ParseVabHeader(b); });
    }
    audio[0] = byte{0x50};
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });
    audio[0] = byte{};
    audio.pop_back();
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });

    std::vector msg{byte{8},  byte{}, byte{10},   byte{}, byte{8},   byte{},
                    byte{11}, byte{}, byte{0x41}, byte{}, byte{0xef}};
    auto mt = ParseMessages(msg);
    Require(mt.messages.size() == 2 && mt.slots[2] == 0 && !mt.slots[3], "msg");
    auto recs = mt.messages;
    recs[0].push_back(byte{});
    msg[2] = byte{11};
    msg[6] = byte{12};
    msg.insert(msg.begin() + 10, byte{});
    Require(EncodeMessages({mt.slots, recs}) == msg, "msg resize");
    for (i32 o : {7, 13}) {
        msg[2] = static_cast<byte>(o);
        Reject([&] { ParseMessages(msg); });
    }
    Reject([&] { EncodeMessages({{0, 0}, recs}); });
    Reject([&] { EncodeMessages({{1, 0}, recs}); });
    Reject([] { EncodeMessages({{0}, {std::vector<byte>(65534)}}); });

    std::vector mod{byte{2}, byte{1}, byte{}, byte{}, byte{0xfa}, byte{0xef}};
    const auto& code = FindFormat("code");
    Require(code.probe({mod, 0, 0x80195800}) && !code.probe({mod, 3, 0x80195800}) && ParseModule(mod).id == 258 &&
                EncodeModule(ParseModule(mod)) == mod,
            "module");
    Reject([&] { code.Validate({std::span(mod).first(3)}); });

    std::vector res{byte{8}, byte{},  byte{}, byte{},     byte{11}, byte{}, byte{},
                    byte{},  byte{2}, byte{}, byte{0xfa}, byte{2},  byte{}};
    auto rt = ParseResources(res);
    Require(rt.first.messages.size() == 1 && rt.second.messages.empty() && EncodeResources(rt) == res, "res");
    for (auto o : {7, 12, 14}) {
        res[4] = static_cast<byte>(o);
        Reject([&] { ParseResources(res); });
    }

    // Memcard round-trip, corruption, and extension detection.
    auto card = MakeBlankMemcard();
    REQUIRE((card.size() == kMemcardSize && ValidateMemcard(card)));
    CHECK(MemcardFrameChecksum(std::span<const byte, kMemcardFrameSize>(card.data(), kMemcardFrameSize)) == 0x0EU);
    CHECK(MemcardFrameChecksum(
              std::span<const byte, kMemcardFrameSize>(card.data() + kMemcardFrameSize, kMemcardFrameSize)) == 0xA0U);
    CHECK_FALSE(ReadMemcardSlot(card, 1U).info.occupied);
    std::array<byte, kMemcardBlockSize> mc_pl{};
    mc_pl[0] = byte{'S'};
    mc_pl[1] = byte{'C'};
    mc_pl.back() = byte{0x5AU};
    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", mc_pl);
    const auto wr = ReadMemcardSlot(card, 1U);
    CHECK((ValidateMemcard(card) && wr.info.occupied && wr.info.state == kMemcardStateInUseFirst &&
           wr.info.size == kMemcardBlockSize && wr.info.next_block == kMemcardNextBlockEnd &&
           wr.info.filename == "BASLUS-00422TEST" && wr.data == mc_pl));
    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST");
    CHECK((ValidateMemcard(card) && ReadMemcardSlot(card, 1U).data[0] == byte{0}));
    auto bad_mc = card;
    bad_mc[0] = byte{'X'};
    CHECK_FALSE(ValidateMemcard(bad_mc));
    bad_mc = card;
    bad_mc[kMemcardFrameSize + 5U] ^= byte{1};
    CHECK_FALSE(ValidateMemcard(bad_mc));
    CHECK_THROWS_AS(ReadMemcardSlot(bad_mc, 1U), std::runtime_error);
    bad_mc = card;
    bad_mc[63U * kMemcardFrameSize] ^= byte{1};
    CHECK_FALSE(ValidateMemcard(bad_mc));
    bad_mc = card;
    bad_mc[kMemcardFrameSize] = byte{0x77};
    bad_mc[2U * kMemcardFrameSize - 1U] = byte{MemcardFrameChecksum(
        std::span<const byte, kMemcardFrameSize>(bad_mc.data() + kMemcardFrameSize, kMemcardFrameSize))};
    CHECK_FALSE(ValidateMemcard(bad_mc));
    auto multi = MakeBlankMemcard();
    multi[kMemcardFrameSize] = byte{0x52};
    multi[2U * kMemcardFrameSize - 1U] = byte{MemcardFrameChecksum(
        std::span<const byte, kMemcardFrameSize>(multi.data() + kMemcardFrameSize, kMemcardFrameSize))};
    CHECK_THROWS_AS(WriteMemcardSlot(multi, 1U, "BASLUS-00422TEST"), std::runtime_error);
    CHECK_FALSE(ValidateMemcard(std::span<const byte>(card).first(kMemcardSize - 1U)));
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 0U), std::out_of_range);
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 16U), std::out_of_range);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, ""), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "123456789012345678901"), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", std::span<const byte>(mc_pl).first(16U)),
                    std::invalid_argument);
    CHECK((DetectMemcardImageFormat("slot1.mcr") == MemCardImageFormat::Mcr &&
           DetectMemcardImageFormat("CARD.MCD") == MemCardImageFormat::Mcd &&
           DetectMemcardImageFormat("game.Srm") == MemCardImageFormat::Srm &&
           DetectMemcardImageFormat("save.bin") == MemCardImageFormat::Unknown));
}

TEST_CASE("bof3_retail_sprites_texture_registry_str_xa") {
    // Sprite sheets + sprite + packed sprite.
    Require(DecodeSheet(SheetBody(4, {byte{0x02}, byte{0xed}, byte{0x10}, byte{0xab}}), 2, 1, 2) ==
                std::vector<u8>{0, 0, 0, 0xab},
            "hist");
    Require(DecodeSheet(SheetBody(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}}), 2, 1, 2) ==
                std::vector<u8>{0x41, 0x41, 0x41, 0x41},
            "overlap");
    std::vector<u8> alt;
    alt.reserve(20);
    for (u32 i = 0; i < 20; ++i) alt.push_back(static_cast<u8>(i % 2 ? 0x42 : 0x41));
    Require(DecodeSheet(SheetBody(20, {byte{0x03}, byte{0x41}, byte{0x42}, byte{0xee}, byte{0x1f}}), 10, 1, 2) == alt,
            "max copy");
    std::vector<byte> lits{byte{0xff}};
    for (u32 i = 0; i < 8; ++i) lits.push_back(static_cast<byte>(i));
    lits.insert(lits.end(), {byte{0x03}, byte{8}, byte{9}});
    Require(DecodeSheet(SheetBody(10, lits), 5, 1, 2) == std::vector<u8>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, "reload");
    std::vector<byte> wrap;
    for (u32 i = 0; i < 512; i += 8) {
        wrap.push_back(byte{0xff});
        for (u32 j = 0; j < 8; ++j) wrap.push_back(static_cast<byte>(i + j));
    }
    wrap.insert(wrap.end(), {byte{0x00}, byte{0xff}, byte{0x11}});
    const auto wp = DecodeSheet(SheetBody(516, wrap), 258, 1, 2);
    Require(wp.size() == 516 && wp[511] == 255 &&
                std::vector<u8>(wp.end() - 4, wp.end()) == std::vector<u8>{17, 18, 19, 20},
            "wrap");
    Require(DecodeSheet({byte{0xe1}, byte{0x03}, byte{0x11}, byte{0x00}}, 2, 1, 1) == std::vector<u8>{1, 31, 0, 17},
            "st1");
    Reject([&] { (void)DecodeSheet({byte{0xe1}, byte{0x03}, byte{0x11}}, 2, 1, 1); });
    for (const auto& bad_tok :
         {std::vector<byte>{}, std::vector<byte>{byte{0x01}}, std::vector<byte>{byte{0x00}, byte{0xee}},
          std::vector<byte>{byte{0x02}, byte{0xee}, byte{0x10}, byte{0xab}},
          std::vector<byte>{byte{0x01}, byte{0x41}, byte{0xee}, byte{0x1f}}})
        Reject([&] { (void)DecodeSheet(SheetBody(4, bad_tok), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(5, {byte{0x01}, byte{0x41}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {}), 2, 1, 0); });
    const auto ob = SheetBody(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}});
    for (usize cut = 0; cut < ob.size(); ++cut)
        Reject([&] { (void)DecodeSheet({ob.begin(), ob.begin() + static_cast<isize>(cut)}, 2, 1, 2); });

    auto sb = SpriteFixture();
    const auto sp = ParseSprite(sb);
    const auto& sec = sp.Sections().front();
    Require(sec.records.size() == 1 && sec.records[0].mirror == 1 && sec.palettes[0][31] == 0x8000 &&
                sec.animations[0].frames[0][0].x == -2 && EncodeSprite(sp) == sb,
            "sprite");
    for (i32 p : {0, 4, 8, 12, 16, 20, 32, 100, 105, 106, 108}) {
        auto b = sb;
        b[p] = byte{255};
        Reject([&] { ParseSprite(b); });
    }
    auto alias = sb;
    alias.insert(alias.begin() + 100, {byte{4}, byte{}});
    alias[102] = byte{4};
    alias[12] = byte{118};
    alias[119] = byte{1};
    auto sh = ParseSprite(alias);
    Require(sh.Sections()[0].animation_slots.size() == 2 && sh.Sections()[0].animations.size() == 1 &&
                EncodeSprite(sh) == alias,
            "alias");
    sb[24] = byte{2};
    Reject([&] { ParseSprite(sb); });
    Reject([&] { ParseSprite(std::span(sb).first(3)); });

    auto raw = SpriteFixture();
    std::vector packed{byte{125}, byte{0}, byte{0}, byte{0}, byte{255}, byte{255}, byte{16}, byte{21}};
    packed.insert(packed.end(), raw.begin(), raw.begin() + 37);
    packed.insert(packed.end(), {byte{0xef}, byte{255}, byte{44}, byte{16}, byte{10}});
    packed.insert(packed.end(), raw.begin() + 99, raw.end());
    packed.insert(packed.end(), {byte{255}, byte{0xad}});
    auto ps = ParsePackedSprite(packed);
    Require(ps.Runs().size() == 3 && ps.Runs()[1].distance == 1 && EncodeSprite(ps.Sprite()) == raw &&
                EncodePackedSprite(ps) == packed,
            "packed");
    for (i32 p : {0, 4, 6, 7, 45, 46, 47, 49}) {
        auto b = packed;
        b[p] = byte{};
        Reject([&] { ParsePackedSprite(b); });
    }
    for (usize i = 0; i + 1 < packed.size(); ++i) Reject([&] { ParsePackedSprite(std::span(packed).first(i)); });

    // Texture, palette, TIM, registry.
    std::vector<byte> tiles(8192);
    tiles[64] = byte{1};
    tiles[2049] = byte{0x80};
    tiles[4096] = byte{3};
    const auto tex = ParseTexture(0xc3e182ab, tiles);
    const auto& g = tex.image;
    Require(g.x == 96 && g.y == 32 && g.width == 64 && g.height == 64 && g.words[64] == 1 && g.words[32] == 0x8000 &&
                g.words[2048] == 3 && EncodeTexture(tex) == tiles,
            "tex");
    auto unal = tiles;
    unal.insert(unal.begin(), byte{0xa5});
    Require(ParseTexture(0xc3e182ab, std::span(unal).subspan(1)).image.words == g.words, "unal");
    Reject([&] { ParseTexture(0, tiles); });
    Reject([&] { ParseTexture(0x300, tiles); });
    Reject([&] { ParseTexture(0x100, std::span(tiles).first(2047)); });
    Reject([&] { EncodeTexture({0x200, g}); });

    std::vector<byte> cols(32);
    cols[1] = byte{0x80};
    auto pal = ParsePalette(0x80033800, cols);
    Require(pal.colors[0] == 0x8000 && EncodePalette(pal) == cols, "pal");
    Reject([&] { ParsePalette(0x800377fe, cols); });
    Reject([&] { ParsePalette(0x80033800, std::span(cols).first(31)); });

    WordGrid clut{16, 480, 16, 1, pal.colors};
    auto tim_b = EncodeTim({TimMode::Indexed4, clut, g, {byte{0xac}}, 0x100});
    auto tim = DecodeTim(tim_b);
    Require(tim_b[0] == byte{16} && tim_b[4] == byte{8} && tim_b[8] == byte{44} && tim.clut &&
                tim.clut->words == pal.colors && tim.image.words == g.words && EncodeTim(tim) == tim_b,
            "TIM");
    Reject([&] { DecodeTim(std::span(tim_b).first(tim_b.size() - 2)); });
    Reject([&] { EncodeTim({TimMode::Direct15, clut, g}); });
    Reject([&] { EncodeTim({TimMode::Indexed8, {}, {0, 0, 65535, 65535, {}}}); });
    for (auto p : {0, 4, 8, 16, 52}) {
        auto b = tim_b;
        b[p] ^= byte{4};
        Reject([&] { DecodeTim(b); });
    }

    auto lay = kUsaAddresses;
    lay.modules[0] += 4;
    std::vector rel{byte{1}, byte{}, byte{}, byte{}};
    Require(!ClassifyEntry({rel, 0, lay.modules[0]}) && !ClassifyEntry({rel, 0, kUsaAddresses.modules[0], lay}),
            "reloc");
    const auto* cf = ClassifyEntry({rel, 0, lay.modules[0], lay});
    Require(cf == &FindFormat("code") && cf->encode(cf->decode({rel, 0, lay.modules[0], lay})) == rel, "moved");
    lay.palettes = {0x81000000, 0x81000010, 0x81000020};
    const auto* pf = ClassifyEntry({rel, 0, lay.palettes.last_start, lay});
    Require(pf == &FindFormat("clut") && pf->encode(pf->decode({rel, 0, lay.palettes.last_start, lay})) == rel,
            "moved pal");
    Reject([&] { pf->Validate({rel, 0, lay.palettes.end - 2, lay}); });
    Reject<std::invalid_argument>([] { FindFormat("emi", "unknown"); });
    Reject<std::invalid_argument>([] { FindFormat("tim", "usa", 2); });
    Reject<std::invalid_argument>([] { FindFormat("missing"); });
    auto img = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {7}}});
    Require(FindFormat("tim").probe({img}) && !ClassifyEntry({img, 99, 0}) &&
                ClassifyEntry({img, 3, 0}) == &FindFormat("vram-upload"),
            "registry");
    std::vector tb{byte{1}, byte{0}};
    Reject([&] { FindFormat("tim").Validate({tb}); });

    // XA + STR.
    std::vector<byte> xa(2336);
    xa[1] = xa[5] = byte{7};
    xa[2] = xa[6] = byte{0x64};
    xa[3] = xa[7] = byte{1};
    xa.back() = byte{0xce};
    auto xs = ParseXa(xa);
    Require(xs.channel == 7 && xs.coding == 1 && EncodeXa(xs) == xa, "XA");
    Reject([&] { ParseXa(std::span(xa).first(2048)); });
    xa[4] = byte{1};
    Reject([&] { ParseXa(xa); });
    Reject([] { EncodeXa({1, 0, 0x66, 0, {}}); });
    Reject([] { EncodeXa({1, 0, 0x64, 2, {}}); });

    std::array<byte, 2328> d{};
    d[0] = byte{0x60};
    d[1] = d[2] = d[8] = byte{1};
    d[3] = byte{0x80};
    d[6] = byte{2};
    d[12] = byte{0xe4};
    d[13] = byte{7};
    d[16] = d[18] = byte{16};
    d[23] = d[35] = byte{0x38};
    d[26] = d[38] = byte{2};
    auto sb2 = EncodeXa({1, 1, 0x42, 0x80, d});
    auto au = EncodeXa({1, 1, 0x64, 0, {}});
    sb2.insert(sb2.end(), au.begin(), au.end());
    Reject([&] { ParseStr(sb2); });
    d[4] = byte{1};
    d[35] = byte{0xaa};
    auto last = EncodeXa({1, 1, 0xc2, 0x80, d});
    sb2.insert(sb2.end(), last.begin(), last.end());
    auto mv = ParseStr(sb2);
    Require(mv.FrameBytes(0).size() == 2020 && mv.FrameBytes(0).back() == byte{0xaa} && EncodeStr(mv) == sb2, "STR");
    for (i32 p : {8, 21, 43, 2 * 2336 + 12, 2 * 2336 + 24}) {
        auto b = sb2;
        b[p] ^= byte{1};
        Reject([&] { ParseStr(b); });
    }
}

TEST_CASE("bof3_retail_golden" * doctest::skip(!GoldenDir().has_value())) {
    const std::filesystem::path root = *GoldenDir();
    const auto blank = fixtures::ReadHostFile(root / "memcard_blank.mcr");
    CHECK((blank.size() == kMemcardSize && ValidateMemcard(blank) && blank == MakeBlankMemcard()));
    const auto one = fixtures::ReadHostFile(root / "memcard_one_slot.mcr");
    auto rec = MakeBlankMemcard();
    WriteMemcardSlot(rec, 1U, "BASLUS-00422TEST");
    CHECK((one.size() == kMemcardSize && ValidateMemcard(one) &&
           ReadMemcardSlot(one, 1U).info.filename == "BASLUS-00422TEST" && rec == one));

    const auto eb = fixtures::ReadHostFile(root / "synthetic.emi");
    const auto emi = ParseEmi(eb);
    CHECK((eb.size() == 6144U && emi.entries.size() == 2U && emi.entries[0].ram_ptr == 0x80010000U &&
           EncodeEmi(emi) == eb));
    const auto tb = fixtures::ReadHostFile(root / "synthetic.tim");
    const auto tim = DecodeTim(tb);
    CHECK((tb.size() == 192U && tim.mode == TimMode::Indexed4 && tim.clut && tim.clut->width == 16U &&
           EncodeTim(tim) == tb));
    const auto vhb = fixtures::ReadHostFile(root / "synthetic.vh");
    const auto vbb = fixtures::ReadHostFile(root / "synthetic.vb");
    const auto vh = ParseVabHeader(vhb);
    const auto vb = ParseVabBody(vbb);
    CHECK_NOTHROW(ValidateBank(vh, vb));
    CHECK((vh.blocks.size() == 1U && vh.tone_count == 1U && vb.frames.size() == 2U && EncodeVabHeader(vh) == vhb &&
           EncodeVabBody(vb) == vbb));
}

TEST_CASE("bof3_retail_disc_corpus" * doctest::skip(!DiscDir().has_value())) {
    const auto& bin = OpenDisc();
    // GAME.EMI tables (abilities, shops, names).
    auto gbytes = bin.Read("ETC/GAME.EMI");
    auto garch = ParseEmi(gbytes);
    auto& ge = garch.entries.at(0);
    Input gin{ge.payload, ge.file_type, ge.ram_ptr};
    const auto& abf = FindFormat("abilities");
    auto abd = abf.decode(gin);
    ge.payload = abf.encode(abd);
    gin.bytes = ge.payload;
    Require(EncodeEmi(garch) == gbytes, "ability rt");
    const auto& shf = FindFormat("shops");
    Require(shf.probe(gin) && ClassifyEntry(gin) == &FindFormat("code") && shf.encode(shf.decode(gin)) == ge.payload,
            "shops rt");
    constexpr std::array<std::tuple<usize, usize, usize>, 6> kNameTabs{{{0x33964, 18, 92},
                                                                        {0x33fdc, 16, 16},
                                                                        {0x340dc, 24, 83},
                                                                        {0x348a4, 22, 68},
                                                                        {0x34e7c, 20, 52},
                                                                        {0x3570c, 20, 228}}};
    for (const auto& [off, stride, cnt] : kNameTabs)
        for (usize i = 0; i < cnt; ++i) {
            auto fld = std::span(ge.payload).subspan(off - 0x800 + i * stride, 12);
            Require(std::ranges::equal(
                        fld, sdk::l10n::EncodeText(sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Name, fld))),
                    "name");
        }

    // All EMI format entries + VAB pairs + textures + STR/XA + full dispatch.
    usize actors = 0;
    usize tiles = 0;
    usize cues = 0;
    usize msgs = 0;
    usize mod_b = 0;
    usize slots = 0;
    usize clips = 0;
    usize res_b = 0;
    usize r1 = 0;
    usize r2 = 0;
    usize ssec = 0;
    usize srec = 0;
    usize spast = 0;
    usize sempty = 0;
    usize scores = 0;
    usize seq_b = 0;
    usize sp_s = 0;
    usize sp_sh = 0;
    usize sp_a = 0;
    usize sp_f = 0;
    usize sp_r = 0;
    const auto& af = FindFormat("area-actors");
    Archives(bin, [&](EmiArchive& a) {
        const auto before = actors;
        for (auto& e : a.entries) {
            Input in{e.payload, e.file_type, e.ram_ptr};
            if (!af.probe(in)) continue;
            auto d = af.decode(in);
            auto sc = std::ranges::find(a.entries, 0x800d3800u, &EmiEntry::ram_ptr);
            std::any_cast<const ActorTable&>(d).ValidateSections(ParseScript(sc->payload).Sections().size());
            e.payload = af.encode(d);
            ++actors;
        }
        return before != actors;
    });
    Require(actors == 200, "actors");
    Entries<AreaMap>(bin, "area-map", 200, [&](const AreaMap& m) { tiles += m.Layout().tiles.size(); });
    Entries<CellGrid>(bin, "area-cells", 191, [](const CellGrid&) {});
    Entries<CueTable>(bin, "cues", 904, [&](const CueTable& t) { cues += t.records.size(); });
    Entries<EncounterBlock>(bin, "area-encounters", 200,
                            [](const EncounterBlock& b) { Require(b.tail.empty(), "enc tail"); });
    Entries<MessageTable>(bin, "area-message", 200, [&](const MessageTable& t) {
        for (const auto& m : t.messages) {
            Require(sdk::l10n::EncodeText(sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Message, m)) == m, "msg");
            ++msgs;
        }
    });
    std::set<u32> aux;
    Entries<ModuleImage>(bin, "area-aux", 9, [&](const ModuleImage& i) { aux.insert(i.id); });
    Entries<ModuleImage>(bin, "code", 548, [&](const ModuleImage& i) { mod_b += 4 + i.body.size(); });
    Entries<PackedSprite>(bin, "packed-sprite", 65, [&](const PackedSprite& p) {
        for (const auto& s : p.Sprite().Sections()) {
            slots += s.animation_slots.size();
            clips += s.animations.size();
        }
    });
    Entries<Reserve>(bin, "reserve", 53, [&](Reserve r) { res_b += r.size; });
    Entries<ResourceTable>(bin, "resources", 44, [&](const ResourceTable& t) {
        r1 += t.first.messages.size();
        r2 += t.second.messages.size();
    });
    auto insp = [&](const ScriptTable& sc) {
        for (const auto& s : sc.Sections()) {
            ++ssec;
            srec += s.records.size();
            for (const auto& c : s.records) {
                if (!c) {
                    ++sempty;
                    continue;
                }
                spast += std::ranges::count_if(
                    c->steps, [&](auto st) { return st.delay < 128 && st.target == c->frames.size(); });
            }
        }
    };
    Entries<ScriptTable>(bin, "area-script", 200, insp);
    Entries<ScriptTable>(bin, "battle-script", 42, insp);
    Entries<ScriptTable>(bin, "bmagic-script", 40, insp);
    Entries<SequencePackage>(bin, "sep", 119, [&](const SequencePackage& p) {
        scores += p.sequences.size();
        for (const auto& s : p.sequences) seq_b += s.score.size();
    });
    Entries<SpriteData>(bin, "raw-sprite", 76, [&](const SpriteData& sp) {
        for (const auto& s : sp.Sections()) {
            ++sp_s;
            sp_sh += s.sheets.size();
            sp_a += s.animations.size();
            sp_r += s.records.size();
            for (const auto& c : s.animations) sp_f += c.frames.size();
        }
    });
    Require(tiles == 1263531 && cues == 8608 && msgs == 11336 && aux.size() == 9 && mod_b == 14694370 &&
                slots == 6558 && clips == 6554 && res_b == 765896 && r1 == 6228 && r2 == 19624 && ssec == 2546 &&
                srec == 15145 && sempty == 23 && spast == 88 && scores == 476 && seq_b == 1829401 && sp_s == 78 &&
                sp_sh == 741 && sp_a == 995 && sp_f == 8142 && sp_r == 4382,
            "corpus counts");

    const auto& up = FindFormat("vram-upload");
    const auto& cl = FindFormat("clut");
    const auto& vh = FindFormat("vab-header");
    const auto& vb = FindFormat("vab-body");
    u32 texs = 0;
    u32 pals = 0;
    u32 pairs = 0;
    u32 bodies = 0;
    u32 tones = 0;
    u32 samps = 0;
    usize disp = 0;
    std::set<std::string_view> ids;
    Archives(bin, [&](EmiArchive& a) {
        for (auto& e : a.entries) {
            Input in{e.payload, e.file_type, e.ram_ptr};
            const auto* f = ClassifyEntry(in);
            Require(f != nullptr, "unclassified");
            ids.insert(f->id);
            if (up.probe(in)) {
                auto d = up.decode(in);
                e.payload = EncodeTexture(
                    {e.ram_ptr,
                     DecodeTim(EncodeTim({TimMode::Direct15, {}, std::any_cast<const TextureData&>(d).image})).image});
                ++texs;
            } else {
                if (cl.probe(in)) ++pals;
                if (vb.probe(in)) ++bodies;
                if (vh.probe(in)) {
                    auto m = std::ranges::find_if(a.entries, [&](auto& x) {
                        return x.ram_ptr == in.address && vb.probe({x.payload, x.file_type, x.ram_ptr});
                    });
                    const auto vh_decoded = vh.decode(in);
                    const auto vb_decoded = vb.decode({m->payload, m->file_type, m->ram_ptr});
                    const auto& h = std::any_cast<const VabHeader&>(vh_decoded);
                    ValidateBank(h, std::any_cast<const VabBody&>(vb_decoded));
                    tones += h.tone_count;
                    samps += h.sample_count;
                    ++pairs;
                }
                e.payload = f->encode(f->decode(in));
            }
            ++disp;
        }
        return true;
    });
    Require(texs == 593 && pals == 620 && pairs == 1020 && bodies == pairs && tones == 21112 && samps == 8385 &&
                disp == 6344 && ids.size() == 20,
            "dispatch/vab/tex");

    auto str_b = ReadAsset(bin.files, "logo/capcom30.str", 4 * 1024 * 1024).value();
    const auto& sf = FindFormat("str");
    auto sd = sf.decode({str_b});
    const auto& mv = std::any_cast<const Movie&>(sd);
    Require(mv.Frames().size() == 231 && mv.Sectors().size() == 1155 && sf.encode(sd) == str_b, "movie");
    const auto& xf = FindFormat("xa");
    u32 xsec = 0;
    u32 xau = 0;
    for (const auto* p : {"bmag_xa/magic00.str", "sce_xa/s_xa00.str", "sce_xa/voice.str"}) {
        auto f = bin.files.Open(bin.prefix + p).value();
        std::array<byte, kXaRawHeaderBytes> pre{};
        Require(f->ReadAt(0, pre) == pre.size(), "xa hdr");
        std::vector<byte> buf((f->size() % kXaRawSectorSizeBytes == 0 && HasRawCdSyncPrefix(pre))
                                  ? kXaRawSectorSizeBytes
                                  : kXaSectorSizeBytes);
        for (u64 at = 0; at < f->size(); at += buf.size()) {
            Require(f->ReadAt(at, buf) == buf.size() && xf.probe({buf}), "xa sec");
            auto dec = xf.decode({buf});
            if (std::any_cast<const XaSector&>(dec).submode & 4) ++xau;
            Require(std::ranges::equal(xf.encode(dec), buf), "xa rt");
            ++xsec;
        }
    }
    Require(xsec == 59360 && xau == 26455, "XA coverage");
}
