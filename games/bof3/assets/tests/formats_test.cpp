#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/animation.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/cells.hpp>
#include <bof3/assets/formats/cues.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/font.hpp>
#include <bof3/assets/formats/localization_registry.hpp>
#include <bof3/assets/formats/memcard.hpp>
#include <bof3/assets/formats/memcard_save_bridge.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/module.hpp>
#include <bof3/assets/formats/mounted.hpp>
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
#include <engine/platform/fs/directory_mount.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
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

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Error = std::runtime_error, class Operation>
void Reject(Operation operation, std::string_view needle = {}) {
    try {
        operation();
    } catch (const Error& error) {
        if (!needle.empty())
            Require(std::string_view(error.what()).find(needle) != std::string_view::npos,
                    "rejection had an unexpected diagnostic");
        return;
    }
    throw std::runtime_error("accepted malformed input");
}

struct Disc {
    io::Vfs files;
    std::string prefix;

    explicit Disc(const char* root) {
        auto mount = platform::MakeDirectoryMount(root);
        Require(mount.has_value(), "cannot mount BOF3_DISC_DIR");
        files.Add(*mount);
        if (files.List("bin")) prefix = "bin/";
    }

    std::vector<byte> Read(const std::string& path) const {
        auto bytes = ReadAsset(files, prefix + path, 64 * 1024 * 1024);
        if (!bytes) throw std::runtime_error("cannot read " + path);
        return std::move(*bytes);
    }

    void Collect(std::vector<std::string>& paths, const std::string& directory = {}) const {
        auto entries = files.List(prefix + directory);
        if (!entries) throw std::runtime_error("cannot list " + directory);
        for (const auto& entry : *entries) {
            auto path = directory + entry.name;
            if (entry.directory)
                Collect(paths, path + "/");
            else if (path.ends_with(".emi"))
                paths.push_back(path);
        }
    }
};

template <class Visit> void VisitArchives(const Disc& bin, Visit visit) {
    std::vector<std::string> paths;
    bin.Collect(paths);
    Require(paths.size() == 880, "expected 880 USA archives");
    usize count = 0;
    for (const auto& path : paths) {
        auto bytes = bin.Read(path);
        try {
            auto archive = ParseEmi(bytes);
            count += archive.entries.size();
            visit(bytes, archive);
        } catch (const std::exception& e) {
            throw std::runtime_error(path + " " + e.what());
        }
    }
    Require(count == 6344, "expected 6344 USA archive entries");
}

template <class Check> void Archives(const Disc& bin, Check check) {
    VisitArchives(bin, [&](const auto& bytes, EmiArchive& archive) {
        if (check(archive)) Require(EncodeEmi(archive) == bytes, "archive bytes changed");
    });
}

const char* DiscDirectory() noexcept {
    const auto* path = std::getenv("BOF3_DISC_DIR");
    return path && *path ? path : nullptr;
}

const Disc& OpenDisc() {
    const auto* root = DiscDirectory();
    Require(root != nullptr, "set BOF3_DISC_DIR to the extracted disc root");
    static const Disc mounted(root);
    return mounted;
}

template <class Definition, class Inspect>
void Entries(const Disc& bin, std::string_view id, usize expected, Inspect inspect,
             std::span<const Format> catalog = Formats()) {
    const auto& format = FindFormat(id, "usa", 1, catalog);
    usize count = 0;
    Archives(bin, [&](EmiArchive& archive) {
        const auto before = count;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (!format.probe(input)) continue;
            auto decoded = format.decode(input);
            inspect(std::any_cast<const Definition&>(decoded));
            entry.payload = format.encode(decoded);
            ++count;
        }
        return before != count;
    });
    if (count != expected)
        throw std::runtime_error(std::string(id) + " unexpected entry count " + std::to_string(count));
}

const char* GoldenDir() noexcept {
    if (const char* preferred = std::getenv("OPENBOF_GOLDEN_DIR"); preferred && *preferred) return preferred;
    if (const char* configured = std::getenv(kConfiguredGoldenDirEnv); configured && *configured) return configured;
    return nullptr;
}

std::vector<byte> ReadHostFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    REQUIRE_MESSAGE(in.is_open(), path.string());
    const auto size = in.tellg();
    REQUIRE(size >= 0);
    std::vector<byte> bytes(static_cast<usize>(size));
    in.seekg(0, std::ios::beg);
    if (!bytes.empty()) {
        in.read(reinterpret_cast<char*>(bytes.data()), size);
        REQUIRE(in.good());
    }
    return bytes;
}

std::vector<byte> SpriteFixture() {
    std::vector<byte> bytes(125);
    bytes[0] = byte{16};
    bytes[4] = byte{32};
    bytes[8] = byte{100};
    bytes[12] = byte{116};
    bytes[16] = byte{4};
    bytes[20] = bytes[22] = byte{1};
    bytes[29] = byte{0xef};
    bytes[32] = byte{4};
    bytes[99] = byte{0x80};
    bytes[100] = byte{2};
    bytes[102] = bytes[103] = byte{1};
    bytes[104] = byte{3};
    bytes[106] = byte{2};
    bytes[108] = byte{1};
    bytes[110] = byte{0xfe};
    bytes[115] = byte{0xde};
    bytes[118] = byte{1};
    bytes[119] = byte{0xfa};
    return bytes;
}

EmiArchive SyntheticEmi() {
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    archive.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 2 * kEmiTocEntrySize, byte{0xd7});
    archive.trailing_padding.assign(kEmiSectorSize, byte{0xa5});

    EmiEntry first{0, 0, 0x80100100, 0x00636261, 0x1234, 0xa100, {byte{'a'}, byte{'b'}, byte{'c'}}, {}};
    first.padding.assign(kEmiSectorSize - first.payload.size(), byte{0x31});
    EmiEntry second{
        0, 0, 0x80200200, 0x67666564, 0x4321, 0xa101, {byte{'d'}, byte{'e'}, byte{'f'}, byte{'g'}, byte{'h'}}, {}};
    second.padding.assign(kEmiSectorSize - second.payload.size(), byte{0x32});
    archive.entries = {std::move(first), std::move(second)};
    return archive;
}

std::vector<byte> SheetBody(u32 count, std::vector<byte> tokens) {
    std::vector<byte> body;
    core::AppendLe(body, count);
    body.insert(body.end(), tokens.begin(), tokens.end());
    return body;
}

std::vector<u8> DecodeSheet(const std::vector<byte>& body, u16 width_words, u16 height, u32 storage) {
    return DecodeSpriteSheet(SpriteSheet{width_words, height, storage, body});
}

std::vector<byte> PatternBytes(usize n, u8 seed) {
    std::vector<byte> out(n);
    for (usize i = 0; i < n; ++i) out[i] = static_cast<byte>((usize{seed} + (i * 13U)) & 0xFFU);
    return out;
}

void CheckMemcardCorruption(std::vector<byte>& card, std::span<const byte> payload) {
    auto bad = card;
    bad[0] = byte{'X'};
    CHECK_FALSE(ValidateMemcard(bad));

    bad = card;
    bad[kMemcardFrameSize + 5U] ^= byte{0x01};
    CHECK_FALSE(ValidateMemcard(bad));
    CHECK_THROWS_AS(ReadMemcardSlot(bad, 1U), std::runtime_error);

    bad = card;
    bad[63U * kMemcardFrameSize] ^= byte{0x01};
    CHECK_FALSE(ValidateMemcard(bad));

    bad = card;
    bad[kMemcardFrameSize] = byte{0x77};
    bad[kMemcardFrameSize + kMemcardFrameSize - 1U] = byte{MemcardFrameChecksum(
        std::span<const byte, kMemcardFrameSize>(bad.data() + kMemcardFrameSize, kMemcardFrameSize))};
    CHECK_FALSE(ValidateMemcard(bad));

    auto multi = MakeBlankMemcard();
    multi[kMemcardFrameSize] = byte{0x52};
    multi[kMemcardFrameSize + kMemcardFrameSize - 1U] = byte{MemcardFrameChecksum(
        std::span<const byte, kMemcardFrameSize>(multi.data() + kMemcardFrameSize, kMemcardFrameSize))};
    CHECK_THROWS_AS(WriteMemcardSlot(multi, 1U, "BASLUS-00422TEST"), std::runtime_error);

    CHECK_FALSE(ValidateMemcard(std::span<const byte>(card).first(kMemcardSize - 1U)));
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 0U), std::out_of_range);
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 16U), std::out_of_range);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, ""), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "123456789012345678901"), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", payload.first(16U)), std::invalid_argument);
}

void CheckMemcardBridge(const std::vector<byte>& card, const std::vector<byte>& expected_b,
                        const std::vector<byte>& expected_c) {
    auto imported = ImportMemcardToArchive(card, "retro-profile");
    REQUIRE(imported.has_value());
    CHECK(imported->schema_version == io::kSaveArchiveSchemaVersion);
    REQUIRE(imported->slots.size() == 2U);
    imported->slots[0].UpsertSection({.kind = io::SectionKind::ModData,
                                      .schema_version = 1U,
                                      .namespace_id = "mod.extra",
                                      .data = PatternBytes(16U, 99U)});

    const auto archive_bytes = io::EncodeSaveArchive(*imported);
    REQUIRE(archive_bytes.has_value());
    const auto redecoded = io::DecodeSaveArchive(*archive_bytes);
    REQUIRE(redecoded.has_value());

    const auto exported_card = ExportArchiveToMemcard(*redecoded);
    REQUIRE(exported_card.has_value());
    CHECK(ValidateMemcard(*exported_card));
    const auto reimported = ImportMemcardToArchive(*exported_card);
    REQUIRE(reimported.has_value());
    REQUIRE(reimported->slots.size() == 2U);
    CHECK(reimported->FindSlot("BASLUS-00422B")->payload == expected_b);
    CHECK(reimported->FindSlot("BASLUS-00422C")->payload == expected_c);

    io::SaveArchive big;
    for (u32 i = 0; i < 16U; ++i)
        big.slots.push_back({.id = "s" + std::to_string(i),
                             .title = "S",
                             .payload = PatternBytes(64U, static_cast<u8>(i)),
                             .sections = {}});
    CHECK_FALSE(ExportArchiveToMemcard(big).has_value());
}

void CheckDecodedSpriteSheets() {
    Require(DecodeSheet(SheetBody(4, {byte{0x02}, byte{0xed}, byte{0x10}, byte{0xab}}), 2, 1, 2) ==
                std::vector<u8>{0, 0, 0, 0xab},
            "leading history");
    Require(DecodeSheet(SheetBody(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}}), 2, 1, 2) ==
                std::vector<u8>{0x41, 0x41, 0x41, 0x41},
            "overlap copy");

    std::vector<u8> alternating;
    alternating.reserve(20);
    for (u32 i = 0; i < 20; ++i) alternating.push_back(static_cast<u8>(i % 2 ? 0x42 : 0x41));
    Require(DecodeSheet(SheetBody(20, {byte{0x03}, byte{0x41}, byte{0x42}, byte{0xee}, byte{0x1f}}), 10, 1, 2) ==
                alternating,
            "max copy length");
    std::vector<byte> literals{byte{0xff}};
    for (u32 i = 0; i < 8; ++i) literals.push_back(static_cast<byte>(i));
    literals.insert(literals.end(), {byte{0x03}, byte{8}, byte{9}});
    Require(DecodeSheet(SheetBody(10, literals), 5, 1, 2) == std::vector<u8>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9},
            "flag reload");

    std::vector<byte> wrapped;
    for (u32 i = 0; i < 512; i += 8) {
        wrapped.push_back(byte{0xff});
        for (u32 j = 0; j < 8; ++j) wrapped.push_back(static_cast<byte>(i + j));
    }
    wrapped.insert(wrapped.end(), {byte{0x00}, byte{0xff}, byte{0x11}});
    const auto wrapped_pixels = DecodeSheet(SheetBody(516, wrapped), 258, 1, 2);
    Require(wrapped_pixels.size() == 516 && wrapped_pixels[511] == 255 &&
                std::vector<u8>(wrapped_pixels.end() - 4, wrapped_pixels.end()) == std::vector<u8>{17, 18, 19, 20},
            "ring wrap");

    Require(DecodeSheet({byte{0xe1}, byte{0x03}, byte{0x11}, byte{0x00}}, 2, 1, 1) == std::vector<u8>{1, 31, 0, 17},
            "storage 1");
    Reject([&] { (void)DecodeSheet({byte{0xe1}, byte{0x03}, byte{0x11}}, 2, 1, 1); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {byte{0x01}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {byte{0x00}, byte{0xee}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(5, {byte{0x01}, byte{0x41}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {byte{0x02}, byte{0xee}, byte{0x10}, byte{0xab}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x1f}}), 2, 1, 2); });
    Reject([&] { (void)DecodeSheet(SheetBody(4, {}), 2, 1, 0); });
    const auto overlap_body = SheetBody(4, {byte{0x01}, byte{0x41}, byte{0xee}, byte{0x10}});
    for (usize cut = 0; cut < overlap_body.size(); ++cut)
        Reject([&] {
            (void)DecodeSheet({overlap_body.begin(), overlap_body.begin() + static_cast<isize>(cut)}, 2, 1, 2);
        });
}

void CheckRelocatedRegistry() {
    auto layout = kUsaAddresses;
    layout.modules[0] += 4;
    std::vector bytes{byte{1}, byte{}, byte{}, byte{}};
    Input moved{bytes, 0, layout.modules[0], layout};
    Require(!ClassifyEntry({bytes, 0, moved.address}), "default accepted an unknown module");
    Require(!ClassifyEntry({bytes, 0, kUsaAddresses.modules[0], layout}), "old module still mapped");
    const auto* code = ClassifyEntry(moved);
    Require(code == &FindFormat("code") && code->encode(code->decode(moved)) == bytes, "moved module");

    layout.palettes = {0x81000000, 0x81000010, 0x81000020};
    Input palette{bytes, 0, layout.palettes.last_start, layout};
    const auto* clut = ClassifyEntry(palette);
    Require(clut == &FindFormat("clut") && clut->encode(clut->decode(palette)) == bytes, "moved palette");
    Reject([&] { clut->Validate({bytes, 0, layout.palettes.end - 2, layout}); });
}

constexpr usize kShopStart = 0x34a8c;
constexpr usize kShopLast = kShopStart + 39 * 23;
constexpr usize kShopEnd = kShopLast + 23;

void CheckShopTableFull() {
    std::vector<byte> payload(kShopEnd + 9, byte{0xac});
    for (usize i = kShopStart; i < kShopEnd; i += 23) payload[i] = byte{0};
    payload[kShopStart + 1] = byte{0xff};
    payload[kShopLast] = byte{11};
    for (i32 i = 0; i < 11; ++i) {
        payload[kShopLast + 1 + 2 * i] = byte{4};
        payload[kShopLast + 2 + 2 * i] = byte{15};
    }
    const auto shops = ParseShops(payload);
    Require(shops.GetRows()[0].slots[0].category == ShopCategory::Empty, "lost empty marker");
    Require(shops.GetRows()[39].slots[10].category == ShopCategory::Vital, "wrong final category");

    auto out = payload;
    std::fill(out.begin() + kShopStart, out.begin() + kShopEnd, byte{});
    EncodeShops(shops, out);
    Require(out == payload, "changed inactive bytes or surrounding data");
    auto short_span = std::span(out).first(kShopEnd - 1);
    Reject([&] { ParseShops(short_span); });
    Reject([&] { EncodeShops(shops, short_span); });
    Require(out == payload, "partial write");
    out[kShopLast] = byte{12};
    Reject([&] { ParseShops(out); });
    out[kShopLast] = byte{11};
    for (auto category : {5, 255}) {
        out[kShopLast + 1] = static_cast<byte>(category);
        Reject([&] { ParseShops(out); });
    }
    auto rows = shops.GetRows();
    constexpr std::array<u8, 5> kLimits{92, 83, 68, 52, 16};
    for (usize i = 0; i < kLimits.size(); ++i) {
        auto& slot = rows.back().slots.back();
        slot = {static_cast<ShopCategory>(i), kLimits[i]};
        Reject([&] { (void)ShopTable(rows); });
        --slot.index;
        EncodeShops(ShopTable(rows), out);
        out[kShopEnd - 1] = byte{kLimits[i]};
        Reject([&] { ParseShops(out); });
    }
}

void CheckGoldenMemcard(const std::filesystem::path& root) {
    const auto blank = ReadHostFile(root / "memcard_blank.mcr");
    REQUIRE(blank.size() == kMemcardSize);
    CHECK(ValidateMemcard(blank));
    CHECK(blank == MakeBlankMemcard());
    CHECK(MemcardFrameChecksum(std::span<const byte, kMemcardFrameSize>(blank.data(), kMemcardFrameSize)) == 14U);
    CHECK(MemcardFrameChecksum(
              std::span<const byte, kMemcardFrameSize>(blank.data() + kMemcardFrameSize, kMemcardFrameSize)) == 160U);

    const auto one_slot = ReadHostFile(root / "memcard_one_slot.mcr");
    REQUIRE(one_slot.size() == kMemcardSize);
    CHECK(ValidateMemcard(one_slot));
    const auto slot1 = ReadMemcardSlot(one_slot, 1U);
    CHECK(slot1.info.occupied);
    CHECK(slot1.info.filename == "BASLUS-00422TEST");
    CHECK(slot1.info.size == kMemcardBlockSize);
    CHECK(slot1.info.next_block == kMemcardNextBlockEnd);
    CHECK(MemcardFrameChecksum(std::span<const byte, kMemcardFrameSize>(one_slot.data() + kMemcardFrameSize,
                                                                        kMemcardFrameSize)) == 100U);
    auto recreated = MakeBlankMemcard();
    WriteMemcardSlot(recreated, 1U, "BASLUS-00422TEST");
    CHECK(recreated == one_slot);
}

void CheckGoldenAssets(const std::filesystem::path& root) {
    const auto emi_bytes = ReadHostFile(root / "synthetic.emi");
    CHECK(emi_bytes.size() == 6144U);
    const auto emi = ParseEmi(emi_bytes);
    CHECK(emi.version == 0U);
    CHECK(std::string_view(reinterpret_cast<const char*>(emi.magic.data()), emi.magic.size()) == "MATH_TBL");
    REQUIRE(emi.entries.size() == 2U);
    CHECK(emi.entries[0].size == 192U);
    CHECK(emi.entries[0].ram_ptr == 0x80010000U);
    CHECK(emi.entries[0].file_type == 0U);
    CHECK(emi.entries[1].size == 256U);
    CHECK(emi.entries[1].ram_ptr == 0x80020000U);
    CHECK(emi.entries[1].file_type == 0U);
    CHECK(EncodeEmi(emi) == emi_bytes);

    const auto tim_bytes = ReadHostFile(root / "synthetic.tim");
    CHECK(tim_bytes.size() == 192U);
    const auto tim = DecodeTim(tim_bytes);
    CHECK(tim.mode == TimMode::Indexed4);
    REQUIRE(tim.clut.has_value());
    CHECK(tim.clut->width == 16U);
    CHECK(tim.clut->height == 1U);
    CHECK(tim.image.width == 4U);
    CHECK(tim.image.height == 16U);
    CHECK(EncodeTim(tim) == tim_bytes);

    const auto vh_bytes = ReadHostFile(root / "synthetic.vh");
    const auto vb_bytes = ReadHostFile(root / "synthetic.vb");
    CHECK(vh_bytes.size() == 3104U);
    CHECK(vb_bytes.size() == 32U);
    const auto header = ParseVabHeader(vh_bytes);
    const auto body = ParseVabBody(vb_bytes);
    CHECK_NOTHROW(ValidateBank(header, body));
    CHECK(header.blocks.size() == 1U);
    CHECK(header.tone_count == 1U);
    CHECK(header.sample_count == 1U);
    CHECK(body.frames.size() == 2U);
    CHECK(EncodeVabHeader(header) == vh_bytes);
    CHECK(EncodeVabBody(body) == vb_bytes);
}

void CheckRetailGameTables(const Disc& bin) {
    auto bytes = bin.Read("ETC/GAME.EMI");
    const auto& emi = FindFormat("emi");
    Require(emi.probe({bytes}) && emi.encode(emi.decode({bytes})) == bytes, "archive dispatch");
    auto archive = ParseEmi(bytes);
    auto& entry = archive.entries.at(0);
    Input input{entry.payload, entry.file_type, entry.ram_ptr};

    const auto& abilities = FindFormat("abilities");
    Require(abilities.probe(input), "ability probe");
    auto ab_decoded = abilities.decode(input);
    entry.payload = abilities.encode(ab_decoded);
    Require(EncodeEmi(archive) == bytes, "ability round trip");
    const auto& ab_table = std::any_cast<const AbilityTable&>(ab_decoded);
    auto ab_rows = ab_table.rows;
    ab_rows.at(227).cost ^= 1;
    entry.payload = EncodeAbilities({ab_rows, ab_table.prefix, ab_table.suffix});
    bytes.at(0x3570c + 227 * 20 + 14) ^= byte{1};
    Require(EncodeEmi(archive) == bytes, "ability edit escaped one field");
    bytes.at(0x3570c + 227 * 20 + 14) ^= byte{1};
    entry.payload = abilities.encode(ab_decoded);

    const auto& shops_fmt = FindFormat("shops");
    Require(shops_fmt.probe(input) && ClassifyEntry(input) == &FindFormat("code"), "GAME dispatch");
    auto shops_decoded = shops_fmt.decode(input);
    Require(std::any_cast<ShopPayload>(&shops_decoded) && shops_fmt.encode(shops_decoded) == entry.payload, "shops");
    const auto shops = ParseShops(entry.payload);
    auto srows = shops.GetRows();
    Require(srows.front().count > 0, "missing retail stock");
    srows.front().slots.front().index ^= 1;
    EncodeShops(ShopTable(srows), entry.payload);
    auto edited = EncodeEmi(archive);
    edited.at(0x3528c + 2) ^= byte{1};
    Require(edited == bytes, "edit changed bytes outside one reference");
    std::fill(entry.payload.begin() + kShopStart, entry.payload.begin() + kShopEnd, byte{});
    EncodeShops(shops, entry.payload);

    struct Table {
        usize offset, stride, count;
    };
    constexpr Table kTables[]{{0x33964, 18, 92}, {0x33fdc, 16, 16}, {0x340dc, 24, 83},
                              {0x348a4, 22, 68}, {0x34e7c, 20, 52}, {0x3570c, 20, 228}};
    for (auto table : kTables) {
        auto pos = table.offset - 0x800;
        Require(pos + table.stride * table.count <= entry.payload.size(), "short name table");
        for (usize i = 0; i < table.count; ++i, pos += table.stride) {
            auto field = std::span(entry.payload).subspan(pos, 12);
            auto result = sdk::l10n::EncodeText(sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Name, field));
            Require(std::ranges::equal(field, result), "text field changed");
            std::ranges::copy(result, field.begin());
        }
    }
    Require(EncodeEmi(archive) == bytes, "GAME round trip failed");
}

void CheckRetailVabPairs(const Disc& bin) {
    const auto& vh = FindFormat("vab-header");
    const auto& vb = FindFormat("vab-body");
    u32 pairs = 0;
    u32 bodies = 0;
    u32 tones = 0;
    u32 samples = 0;
    Archives(bin, [&](EmiArchive& archive) {
        const auto before = pairs;
        std::set<u32> paired;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (vb.probe(input)) ++bodies;
            if (!vh.probe(input)) continue;
            Require(paired.insert(input.address).second, "duplicate header load argument");
            auto match = std::ranges::find_if(archive.entries, [&](auto& e) {
                return e.ram_ptr == input.address && vb.probe({e.payload, e.file_type, e.ram_ptr});
            });
            Require(match != archive.entries.end(), "missing bank body");
            auto h = vh.decode(input);
            auto b = vb.decode({match->payload, match->file_type, match->ram_ptr});
            const auto& header = std::any_cast<const VabHeader&>(h);
            ValidateBank(header, std::any_cast<const VabBody&>(b));
            tones += header.tone_count;
            samples += header.sample_count;
            entry.payload = vh.encode(h);
            match->payload = vb.encode(b);
            ++pairs;
        }
        return before != pairs;
    });
    Require(pairs == 1020 && bodies == pairs && tones == 21112 && samples == 8385, "bank coverage");
}

void CheckRetailStrXaAndDispatch(const Disc& bin) {
    Require(!bin.prefix.empty(), "the movie requires the extracted disc root including LOGO");
    auto str_bytes = ReadAsset(bin.files, "logo/capcom30.str", 4 * 1024 * 1024).value();
    const auto& str_fmt = FindFormat("str");
    Require(str_fmt.probe({str_bytes}), "movie probe");
    auto str_decoded = str_fmt.decode({str_bytes});
    const auto& movie = std::any_cast<const Movie&>(str_decoded);
    Require(movie.Frames().size() == 231 && movie.Sectors().size() == 1155, "movie coverage");
    u32 chunks = 0;
    for (const auto& f : movie.Frames()) {
        chunks += f.chunks;
        Require(f.width == 320 && f.height == 240, "movie dimensions");
    }
    Require(chunks == 1011 && str_fmt.encode(str_decoded) == str_bytes, "movie round trip");

    const auto& xa_fmt = FindFormat("xa");
    u32 xa_sectors = 0;
    u32 xa_audio = 0;
    for (const auto* path : {"bmag_xa/magic00.str", "sce_xa/s_xa00.str", "sce_xa/voice.str"}) {
        auto file = bin.files.Open(bin.prefix + path).value();
        std::array<byte, kXaRawHeaderBytes> prefix{};
        Require(file->ReadAt(0, prefix) == prefix.size(), "incomplete XA header");
        const usize stride = (file->size() % kXaRawSectorSizeBytes == 0 && HasRawCdSyncPrefix(prefix))
                                 ? kXaRawSectorSizeBytes
                                 : kXaSectorSizeBytes;
        std::vector<byte> buf(stride);
        for (u64 at = 0; at < file->size(); at += buf.size()) {
            Require(file->ReadAt(at, buf) == buf.size() && xa_fmt.probe({buf}), "incomplete or invalid XA sector");
            auto dec = xa_fmt.decode({buf});
            if (std::any_cast<const XaSector&>(dec).submode & 4) ++xa_audio;
            Require(std::ranges::equal(xa_fmt.encode(dec), buf), "XA sector changed");
            ++xa_sectors;
        }
    }
    Require(xa_sectors == 59360 && xa_audio == 26455, "XA stream coverage");

    std::set<std::string_view> ids;
    usize dispatched = 0;
    Archives(bin, [&](EmiArchive& archive) {
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            const auto* fmt = ClassifyEntry(input);
            Require(fmt, "unclassified EMI entry");
            ids.insert(fmt->id);
            entry.payload = fmt->encode(fmt->decode(input));
            ++dispatched;
        }
        return true;
    });
    Require(dispatched == 6344 && ids.size() == 20, "incomplete EMI dispatch");
}

} // namespace

TEST_CASE("bof3_retail_emi") {
    auto original = EncodeEmi(SyntheticEmi());
    original[kEmiHeaderSize + kEmiTocEntrySize + 8] = byte{0xfa};
    const auto parsed = ParseEmi(original);
    Require(parsed.version == 0x76543210 && parsed.entries.size() == 2 && parsed.entries[0].offset == kEmiSectorSize &&
                parsed.entries[1].offset == 2 * kEmiSectorSize,
            "entry offsets were not parsed");
    Require(parsed.entries[0].table_unknown == 0xa100 && parsed.header_padding.front() == byte{0xd7} &&
                parsed.entries[0].padding.front() == byte{0x31} && parsed.trailing_padding.front() == byte{0xa5},
            "unknown table words or padding were not retained");
    Require(EncodeEmi(parsed) == original, "unchanged archive did not round-trip exactly");

    const std::vector<byte> replacement{byte{'X'}, byte{'Y'}, byte{'Z'}};
    auto expected = original;
    for (usize i = 0; i < replacement.size(); ++i) expected.at(kEmiSectorSize + i) = replacement[i];
    expected[kEmiHeaderSize + 8] = byte{'X'};
    expected[kEmiHeaderSize + 9] = byte{'Y'};
    expected[kEmiHeaderSize + 10] = byte{'Z'};
    expected[kEmiHeaderSize + 11] = byte{0};
    const EmiReplacement same_size{0, replacement};
    Require(RebuildEmi(original, std::span(&same_size, 1)) == expected, "same-length edit mismatch");

    std::vector<byte> larger(kEmiSectorSize + 2, byte{0x44});
    const EmiReplacement changed_size{0, larger};
    const EmiRelocation relocation{1, 0x80400400};
    const auto resized_archive = ParseEmi(RebuildEmi(original, std::span(&changed_size, 1), std::span(&relocation, 1)));
    Require(resized_archive.entries[0].size == larger.size() &&
                resized_archive.entries[1].offset == 3 * kEmiSectorSize &&
                resized_archive.entries[1].ram_ptr == relocation.ram_ptr &&
                resized_archive.entries[0].first_word == 0x44444444,
            "resized entry did not regenerate layout or apply relocation");

    auto bad = original;
    bad[8] = byte{0};
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "bad magic");
    bad = original;
    bad[0] = bad[1] = bad[2] = byte{0xff};
    bad[3] = byte{0x7f};
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "entry table");
    bad = original;
    bad.pop_back();
    Reject<std::exception>([&] { (void)ParseEmi(bad); }, "sector aligned");
    const EmiReplacement out_of_range{2, replacement};
    Reject<std::exception>([&] { (void)RebuildEmi(original, std::span(&out_of_range, 1)); }, "out of range");
    const EmiReplacement duplicate[] = {{0, replacement}, {0, replacement}};
    Reject<std::exception>([&] { (void)RebuildEmi(original, duplicate); }, "multiple replacements");
}

TEST_CASE("bof3_retail_abilities_and_records") {
    std::vector bytes(22, byte{0xfa});
    bytes[14] = byte{3};
    bytes[15] = byte{7};
    auto table = ParseAbilities(bytes, 1, 1);
    auto rows = table.rows;
    Require(rows.at(0).type == 3 && rows[0].cost == 7, "ability offsets");
    rows[0].cost = 8;
    bytes[15] = byte{8};
    Require(EncodeAbilities({rows, table.prefix, table.suffix}) == bytes, "ability residue");
    Reject([&] { ParseAbilities(bytes, 3, 1); });
    Reject([&] { ParseAbilities(bytes, usize(-1), 1); });
    Reject([&] { EncodeAbilities({std::vector<Ability>(257), {}, {}}); });

    ShopProfile small{1, 1, {1, 0, 0, 0, 0}};
    std::vector<byte> single(25);
    single[1] = byte{1};
    single.back() = byte{0xab};
    const auto shop_table = ParseShops(single, small);
    auto rebuilt = single;
    rebuilt[1] = byte{};
    EncodeShops(shop_table, rebuilt);
    Require(rebuilt == single, "profile bounds");
    single[3] = byte{1};
    Reject([&] { ParseShops(single, small); });
    auto edited = shop_table.GetRows();
    edited.front().slots.front().index = 1;
    Reject([&] { (void)ShopTable(edited, small); });
    small.category_sizes[0] = 2;
    EncodeShops(ShopTable(edited, small), rebuilt);
    Require(rebuilt == single, "larger item table");
    Reject([&] { ParseShops(single, {0, 41, {}}); });
    Reject([&] { ParseShops(single, {0, 1, {257}}); });
    Reject([&] { ParseShops(single, {usize(-1), 1, {}}); });
    CheckShopTableFull();
}

TEST_CASE("bof3_retail_actors_and_encounters") {
    std::vector bytes{byte{1}, byte{},     byte{},  byte{},  byte{3}, byte{1},
                      byte{4}, byte{0xaf}, byte{7}, byte{8}, byte{9}, byte{2}};
    auto table = ParseActors(bytes);
    auto actor = table.actors.at(0);
    Require(actor.id == 259 && actor.clut_select == 0xaf04 && actor.script_section == 2, "actor fields");
    Require(EncodeActors(table) == bytes, "clut high byte");
    table.ValidateSections(3);
    Reject([&] { table.ValidateSections(2); });
    Reject([&] { ParseActors(std::span(bytes).first(11)); });
    Reject([&] { EncodeActors({std::vector<ActorDefinition>(256)}); });
    bytes.resize(4 + 8 * 256);
    bytes[0] = byte{};
    bytes[1] = byte{1};
    Reject([&] { ParseActors(bytes); });

    std::vector<byte> enc(0x489);
    enc[0] = byte{7};
    enc[1] = byte{255};
    constexpr u32 kLast = 72 + 7 * 136;
    enc[kLast + 33] = byte{1};
    enc[kLast + 47] = byte{0xca};
    enc[kLast + 115] = byte{0xab};
    enc[kLast + 128] = byte{7};
    enc[kLast + 135] = byte{0xcd};
    enc.back() = byte{0xab};
    auto block = ParseEncounters(enc);
    const auto& enemy = block.enemies.back();
    Require(enemy.hp == 256 && enemy.actions[3].skills[7] == 0xab && enemy.steal.flags == 0xca, "enemy fields");
    Require(EncodeEncounters(block) == enc, "opaque enemy bytes");
    auto rows = block.encounters;
    rows[0].enemies[1] = 8;
    Reject([&] { EncodeEncounters({rows, block.enemies, {}}); });
    Reject([&] { ParseEncounters(std::span(enc).first(0x487)); });
    enc[kLast + 128] = byte{8};
    Reject([&] { ParseEncounters(enc); });
    enc[kLast + 128] = byte{7};
    enc[0] = byte{8};
    Reject([&] { ParseEncounters(enc); });
}

TEST_CASE("bof3_retail_animation_and_script") {
    std::vector anim{byte{1}, byte{2},    byte{},     byte{},  byte{128}, byte{1}, byte{2},   byte{},
                     byte{1}, byte{0x81}, byte{0xfd}, byte{4}, byte{7},   byte{9}, byte{0xaa}};
    const auto& format = FindFormat("animation");
    auto stream = format.decode({anim});
    const auto& clip = std::any_cast<const AnimationStream&>(stream).clip;
    REQUIRE_MESSAGE((clip.steps.at(1).target == 1 && clip.frames.at(0).at(0).x == -3), "animation fields");
    REQUIRE_MESSAGE(format.encode(stream) == anim, "animation padding");
    for (i32 pos : {0, 1, 3, 5, 6, 8}) {
        auto bad = anim;
        bad[pos] = byte{255};
        Reject([&] { ParseAnimation(bad); });
    }
    auto invalid = clip;
    invalid.steps[0].target = 1;
    Reject([&] { EncodeAnimation({invalid}); });

    std::vector bytes{byte{8}, byte{},  byte{}, byte{},     byte{22}, byte{},  byte{},  byte{},  byte{6},
                      byte{},  byte{6}, byte{}, byte{14},   byte{},   byte{1}, byte{1}, byte{6}, byte{},
                      byte{2}, byte{},  byte{}, byte{0xfa}, byte{2},  byte{},  byte{},  byte{}};
    const auto scripts = ParseScript(bytes);
    const auto& first = scripts.Sections().front();
    Require(scripts.Sections().size() == 2 && first.slots.at(1) == 0 && first.records.size() == 2 &&
                !first.records[1] && first.records[0]->steps.at(0).delay == 6 && EncodeScript(scripts) == bytes,
            "script fields or padding");
    for (i32 pos : {0, 4, 8, 10, 12, 14, 17, 18, 22}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        Reject([&] { ParseScript(bad); });
    }
    bytes[17] = byte{1};
    Require(EncodeScript(ParseScript(bytes)) == bytes, "one-past display reference");
    Reject([&] { ParseAnimation(std::span(bytes).subspan(14, 8)); });
    bytes[10] = byte{4};
    Reject([&] { ParseScript(bytes); });
}

TEST_CASE("bof3_retail_area_cells_and_reserve") {
    std::vector<byte> bytes(105);
    bytes[0] = bytes[1] = byte{1};
    bytes[2] = byte{14};
    bytes[4] = byte{15};
    bytes[6] = byte{16};
    for (u32 i = 8; i < 20; i += 2) bytes[i] = byte{18};
    bytes[20] = byte{13};
    bytes[22] = byte{0xee};
    bytes[32] = byte{18};
    bytes[34] = byte{20};
    bytes[40] = byte{21};
    bytes[36] = byte{22};
    bytes[42] = byte{26};
    bytes[48] = byte{255};
    bytes[53] = bytes[58] = byte{0xca};
    bytes[63] = byte{3};
    bytes[67] = byte{9};
    bytes[74] = byte{1};
    bytes[75] = byte{0xff};
    bytes[90] = byte{3};
    bytes[94] = byte{2};
    bytes[99] = byte{0xab};
    bytes[104] = byte{0x41};
    auto map = ParseArea(bytes);
    const auto& layout = map.Layout();
    Require(layout.tiles.at(0).corners[0] == -1 && layout.banks[0].rectangles.at(0).u == 3 &&
                layout.banks[0].quads.at(0)[0].u == 9 &&
                layout.cells.at(0).commands.at(0).operands.at(0) == 0xab000000 && EncodeArea(map) == bytes,
            "area map fields or padding");
    for (i32 pos : {0, 2, 4, 6, 20, 32, 36, 40, 42, 74, 76, 80, 84, 90, 94, 100}) {
        auto bad = bytes;
        bad[pos] = byte{33};
        Reject([&] { ParseArea(bad); });
    }
    Reject([&] { ParseArea(std::span(bytes).first(47)); });
    bytes.push_back(byte{});
    Reject([&] { ParseArea(bytes); });

    std::vector<byte> cells(5000);
    for (u32 i = 0; i < 256; ++i) cells[i] = static_cast<byte>(i);
    cells.back() = byte{0xf2};
    const auto grid = ParseCells(cells);
    Require(grid.values[9998] == 2 && grid.values.back() == 15 && EncodeCells(grid) == cells, "nibble order");
    auto values = grid.values;
    values[1] = 8;
    cells[0] = byte{0x80};
    Require(EncodeCells({values}) == cells, "edit changed adjacent cells");
    values[1] = 16;
    Reject([&] { EncodeCells({values}); });
    Reject([&] { ParseCells(std::span(cells).first(4999)); });
    cells.push_back(byte{});
    Reject([&] { ParseCells(cells); });

    std::vector<byte> zbuf(5000);
    Input zinput{zbuf, 0, 0x80032000};
    const auto& reserve = FindFormat("reserve");
    const auto& cells_fmt = FindFormat("area-cells");
    Require(reserve.probe(zinput) && !cells_fmt.probe(zinput), "zero reserve classified as grid");
    zbuf.back() = byte{1};
    Require(!reserve.probe(zinput) && cells_fmt.probe(zinput), "grid classified as reserve");
    Reject([&] { reserve.Validate(zinput); });
}

TEST_CASE("bof3_retail_audio_formats") {
    std::vector cues{byte{3}, byte{0x85}, byte{0xb2}, byte{0x51}};
    auto cue_table = ParseCues(cues);
    auto cue = cue_table.records.at(0);
    Require(cue.program == 5 && cue.use_cue_volume && cue.tone == 11 && cue.group == 2 && cue.layers == 2 &&
                cue.voice == 17 && EncodeCues(cue_table) == cues,
            "cue fields");
    cue.tone = 16;
    Reject([&] { EncodeCues({{cue}}); });
    Reject([&] { ParseCues(std::vector<byte>(128)); });
    Reject([&] { ParseCues(std::span(cues).first(3)); });
    for (i32 pos : {0, 3}) {
        auto bad = cues;
        bad[pos] |= byte{128};
        Reject([&] { ParseCues(bad); });
    }

    std::vector<byte> sep{byte{'p'}, byte{'Q'}, byte{'E'}, byte{'S'},  byte{},     byte{},     byte{1}, byte{2},
                          byte{},    byte{48},  byte{7},   byte{0xa1}, byte{0x20}, byte{4},    byte{2}, byte{},
                          byte{},    byte{},    byte{4},   byte{},     byte{0xff}, byte{0x2f}, byte{}};
    auto package = ParseSep(sep);
    auto seq = package.sequences.at(0);
    Require(seq.id == 258 && seq.ticks_per_quarter == 48 && seq.microseconds_per_quarter == 500000 &&
                EncodeSep(package) == sep,
            "SEQ timing or bytes");
    for (auto offset : {0, 4, 15, 21}) {
        auto bad = sep;
        bad[offset] ^= byte{1};
        Reject([&] { ParseSep(bad); });
    }
    sep.push_back(byte{});
    Reject([&] { ParseSep(sep); });
    seq.microseconds_per_quarter = 0x1000000;
    Reject([&] { EncodeSep({{seq}}); });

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
    vh[2080 + 20] = byte{2};
    vh[2080 + 22] = byte{1};
    vh[2594] = byte{2};
    vh.back() = byte{0xfe};
    auto header = ParseVabHeader(vh);
    Require(header.blocks.at(0)[0].sample == 1 && EncodeVabHeader(header) == vh, "tone or padding");
    std::vector<byte> audio(16);
    audio[0] = byte{0x4c};
    audio[1] = byte{7};
    audio.back() = byte{0xa5};
    auto body = ParseVabBody(audio);
    ValidateBank(header, body);
    ValidateBank(header, std::span<const byte>{audio});
    ValidateVabBodyBytes(audio);
    Require(EncodeVabBody(body) == audio, "ADPCM bytes");
    Reject([&] { ValidateBank(header, VabBody{}); });
    Reject([&] { ValidateBank(header, std::span<const byte>{}); });
    for (auto offset : {0, 4, 12, 18, 20, 22, 64, 2100, 2594}) {
        auto bad = vh;
        bad[offset] ^= byte{1};
        Reject([&] { ParseVabHeader(bad); });
    }
    audio[0] = byte{0x50};
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });
    audio[0] = byte{};
    audio.pop_back();
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });
}

TEST_CASE("bof3_retail_font_messages_module_and_resources") {
    std::vector<byte> font(32768);
    font[2048] = byte{0xd3};
    auto sheet = ParseFont(font);
    Require(sheet.indices[128] == 3 && sheet.indices[129] == 13 && EncodeFont(sheet) == font, "font tile order");
    auto indices = sheet.indices;
    indices[0] = 16;
    Reject([&] { EncodeFont({indices}); });
    Reject([&] { ParseFont(std::span(font).first(32767)); });
    Require(LookupGlyphCell(Face::Message, 0x12).x == 16 && LookupGlyphCell(Face::Message, 0x4f).y == 84 &&
                LookupGlyphCell(Face::Small, 0x4f).y == 128 && LookupGlyphCell(Face::Ascii, 0x41).y == 8 &&
                LookupGlyphCell(Face::Digits, 0x39).x == 248,
            "glyph coordinates");
    Reject([] { LookupGlyphCell(Face::Digits, 0x3a); });

    std::vector msg{byte{8},  byte{}, byte{10},   byte{}, byte{8},   byte{},
                    byte{11}, byte{}, byte{0x41}, byte{}, byte{0xef}};
    auto mtable = ParseMessages(msg);
    Require(mtable.messages.size() == 2 && mtable.slots[2] == 0 && !mtable.slots[3], "message aliases");
    auto records = mtable.messages;
    records[0].push_back(byte{});
    msg[2] = byte{11};
    msg[6] = byte{12};
    msg.insert(msg.begin() + 10, byte{});
    Require(EncodeMessages({mtable.slots, records}) == msg, "message resize");
    for (i32 offset : {7, 13}) {
        msg[2] = static_cast<byte>(offset);
        Reject([&] { ParseMessages(msg); });
    }
    Reject([&] { EncodeMessages({{0, 0}, records}); });
    Reject([&] { EncodeMessages({{1, 0}, records}); });
    Reject([] { EncodeMessages({{0}, {std::vector<byte>(65534)}}); });

    std::vector mod{byte{2}, byte{1}, byte{}, byte{}, byte{0xfa}, byte{0xef}};
    const auto& code = FindFormat("code");
    Require(code.probe({mod, 0, 0x80195800}) && !code.probe({mod, 3, 0x80195800}), "code target");
    auto module = ParseModule(mod);
    Require(module.id == 258 && EncodeModule(module) == mod, "module ID or body");
    Reject([&] { code.Validate({std::span(mod).first(3)}); });

    std::vector res{byte{8}, byte{},  byte{}, byte{},     byte{11}, byte{}, byte{},
                    byte{},  byte{2}, byte{}, byte{0xfa}, byte{2},  byte{}};
    auto rtable = ParseResources(res);
    Require(rtable.first.messages.size() == 1 && rtable.second.messages.empty() && EncodeResources(rtable) == res,
            "resource boundaries");
    for (auto offset : {7, 12, 14}) {
        res[4] = static_cast<byte>(offset);
        Reject([&] { ParseResources(res); });
    }
}

TEST_CASE("bof3_retail_memcard") {
    auto card = MakeBlankMemcard();
    REQUIRE(card.size() == kMemcardSize);
    CHECK(ValidateMemcard(card));
    CHECK(MemcardFrameChecksum(std::span<const byte, kMemcardFrameSize>(card.data(), kMemcardFrameSize)) == 0x0EU);
    CHECK(MemcardFrameChecksum(
              std::span<const byte, kMemcardFrameSize>(card.data() + kMemcardFrameSize, kMemcardFrameSize)) == 0xA0U);
    const auto blank_slot1 = ReadMemcardSlot(card, 1U);
    CHECK_FALSE(blank_slot1.info.occupied);
    CHECK(blank_slot1.info.state == kMemcardStateFree);
    CHECK(blank_slot1.info.filename.empty());

    std::array<byte, kMemcardBlockSize> payload{};
    payload[0] = byte{'S'};
    payload[1] = byte{'C'};
    payload[kMemcardBlockSize - 1U] = byte{0x5AU};
    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", payload);
    CHECK(ValidateMemcard(card));
    const auto written = ReadMemcardSlot(card, 1U);
    CHECK(written.info.occupied);
    CHECK(written.info.state == kMemcardStateInUseFirst);
    CHECK(written.info.size == kMemcardBlockSize);
    CHECK(written.info.next_block == kMemcardNextBlockEnd);
    CHECK(written.info.filename == "BASLUS-00422TEST");
    CHECK(written.data == payload);

    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST");
    CHECK(ValidateMemcard(card));
    const auto cleared = ReadMemcardSlot(card, 1U);
    CHECK(cleared.data[0] == byte{0});
    CHECK(cleared.data[kMemcardBlockSize - 1U] == byte{0});
    CheckMemcardCorruption(card, payload);
}

TEST_CASE("bof3_retail_memcard_multiblock_and_bridge") {
    CHECK(DetectMemcardImageFormat("slot1.mcr") == MemCardImageFormat::Mcr);
    CHECK(DetectMemcardImageFormat("CARD.MCD") == MemCardImageFormat::Mcd);
    CHECK(DetectMemcardImageFormat("game.Srm") == MemCardImageFormat::Srm);
    CHECK(DetectMemcardImageFormat("save.bin") == MemCardImageFormat::Unknown);

    auto card = MakeBlankMemcard();
    const auto save_a = PatternBytes(kMemcardBlockSize, 1U);
    const auto save_b = PatternBytes(kMemcardBlockSize * 2U + 123U, 7U);
    CHECK(WriteMemcardSave(card, "BASLUS-00422A", save_a, 1U) == 1U);
    const u32 slot_b = WriteMemcardSave(card, "BASLUS-00422B", save_b);
    CHECK(slot_b == 2U);
    CHECK(ValidateMemcard(card));
    const auto loaded_b = ReadMemcardSave(card, slot_b);
    CHECK(loaded_b.blocks.size() == 3U);
    CHECK(loaded_b.data.size() == kMemcardBlockSize * 3U);
    CHECK(std::equal(save_b.begin(), save_b.end(), loaded_b.data.begin()));

    DeleteMemcardSave(card, 1U);
    CHECK(ValidateMemcard(card));
    const auto save_c = PatternBytes(kMemcardBlockSize + 50U, 19U);
    CHECK(WriteMemcardSave(card, "BASLUS-00422C", save_c) == 1U);
    CHECK(ValidateMemcard(card));
    const auto loaded_c = ReadMemcardSave(card, 1U);
    CHECK(loaded_c.blocks == std::vector<u32>{1U, 5U});
    CHECK(std::equal(save_c.begin(), save_c.end(), loaded_c.data.begin()));

    auto cyclic = card;
    cyclic[kMemcardFrameSize + 8U] = byte{0x00};
    cyclic[kMemcardFrameSize + 9U] = byte{0x00};
    cyclic[kMemcardFrameSize + kMemcardFrameSize - 1U] = byte{MemcardFrameChecksum(
        std::span<const byte, kMemcardFrameSize>(cyclic.data() + kMemcardFrameSize, kMemcardFrameSize))};
    CHECK_THROWS_AS((void)ReadMemcardSave(cyclic, 1U), std::runtime_error);
    CheckMemcardBridge(card, loaded_b.data, loaded_c.data);
}

TEST_CASE("bof3_retail_sprites_and_packed") {
    CheckDecodedSpriteSheets();
    auto bytes = SpriteFixture();
    const auto sprite = ParseSprite(bytes);
    const auto& section = sprite.Sections().front();
    Require(section.records.size() == 1 && section.records[0].mirror == 1 && section.palettes.at(0)[31] == 0x8000 &&
                section.animations.at(0).frames.at(0).at(0).x == -2 && EncodeSprite(sprite) == bytes,
            "sprite fields or padding");
    for (i32 pos : {0, 4, 8, 12, 16, 20, 32, 100, 105, 106, 108}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        Reject([&] { ParseSprite(bad); });
    }
    auto alias = bytes;
    alias.insert(alias.begin() + 100, {byte{4}, byte{}});
    alias[102] = byte{4};
    alias[12] = byte{118};
    alias[119] = byte{1};
    auto shared = ParseSprite(alias);
    const auto& part = shared.Sections().front();
    Require(part.animation_slots.size() == 2 && part.animations.size() == 1 && EncodeSprite(shared) == alias, "alias");
    bytes[24] = byte{2};
    Reject([&] { ParseSprite(bytes); });
    Reject([&] { ParseSprite(std::span(bytes).first(3)); });

    auto raw = SpriteFixture();
    std::vector packed{byte{125}, byte{0}, byte{0}, byte{0}, byte{255}, byte{255}, byte{16}, byte{21}};
    packed.insert(packed.end(), raw.begin(), raw.begin() + 37);
    packed.insert(packed.end(), {byte{0xef}, byte{255}, byte{44}, byte{16}, byte{10}});
    packed.insert(packed.end(), raw.begin() + 99, raw.end());
    packed.insert(packed.end(), {byte{255}, byte{0xad}});
    auto ps = ParsePackedSprite(packed);
    Require(ps.Runs().size() == 3 && ps.Runs()[1].distance == 1 && EncodeSprite(ps.Sprite()) == raw &&
                EncodePackedSprite(ps) == packed,
            "packed sprite");
    for (i32 pos : {0, 4, 6, 7, 45, 46, 47, 49}) {
        auto bad = packed;
        bad[pos] = byte{};
        Reject([&] { ParsePackedSprite(bad); });
    }
    for (usize i = 0; i + 1 < packed.size(); ++i) Reject([&] { ParsePackedSprite(std::span(packed).first(i)); });
}

TEST_CASE("bof3_retail_texture") {
    std::vector<byte> tiles(8192);
    tiles[64] = byte{1};
    tiles[2049] = byte{0x80};
    tiles[4096] = byte{3};
    const auto texture = ParseTexture(0xc3e182ab, tiles);
    const auto& grid = texture.image;
    Require(grid.x == 96 && grid.y == 32 && grid.width == 64 && grid.height == 64 && grid.words[64] == 1 &&
                grid.words[32] == 0x8000 && grid.words[2048] == 3 && EncodeTexture(texture) == tiles,
            "texture upload");
    auto unaligned = tiles;
    unaligned.insert(unaligned.begin(), byte{0xa5});
    const auto offset = ParseTexture(0xc3e182ab, std::span(unaligned).subspan(1));
    Require(offset.image.words == grid.words && EncodeTexture(offset) == tiles, "unaligned upload");
    Reject([&] { ParseTexture(0, tiles); });
    Reject([&] { ParseTexture(0x300, tiles); });
    Reject([&] { ParseTexture(0x100, std::span(tiles).first(2047)); });
    Reject([&] { EncodeTexture({0x200, grid}); });

    std::vector<byte> colors(32);
    colors[1] = byte{0x80};
    auto palette = ParsePalette(0x80033800, colors);
    Require(palette.colors[0] == 0x8000 && EncodePalette(palette) == colors, "palette high bit");
    Reject([&] { ParsePalette(0x800377fe, colors); });
    Reject([&] { ParsePalette(0x80033800, std::span(colors).first(31)); });

    WordGrid clut{16, 480, 16, 1, palette.colors};
    auto tim_bytes = EncodeTim({TimMode::Indexed4, clut, grid, {byte{0xac}}, 0x100});
    Require(tim_bytes[0] == byte{16} && tim_bytes[4] == byte{8} && tim_bytes[8] == byte{44}, "TIM header");
    auto tim = DecodeTim(tim_bytes);
    Require(tim.clut && tim.clut->words == palette.colors && tim.image.words == grid.words &&
                EncodeTim(tim) == tim_bytes,
            "TIM round trip");
    Reject([&] { DecodeTim(std::span(tim_bytes).first(tim_bytes.size() - 2)); });
    Reject([&] { EncodeTim({TimMode::Direct15, clut, grid}); });
    Reject([&] { EncodeTim({TimMode::Indexed8, {}, {0, 0, 65535, 65535, {}}}); });
    for (auto pos : {0, 4, 8, 16, 52}) {
        auto bad = tim_bytes;
        bad[pos] ^= byte{4};
        Reject([&] { DecodeTim(bad); });
    }
}

TEST_CASE("bof3_retail_mounted_and_registry") {
    CheckRelocatedRegistry();
    auto all = LocalizationFormats();
    std::set<std::string_view> ids;
    for (const auto& format : all) {
        Require(ids.insert(format.id).second && !format.family.empty(), "duplicate or unnamed format");
        Require(&FindFormat(format.id, "usa", 1, all) == &format, "wrong registry identity");
    }
    Reject<std::invalid_argument>([] { FindFormat("emi", "unknown"); });
    Reject<std::invalid_argument>([] { FindFormat("tim", "usa", 2); });
    Reject<std::invalid_argument>([] { FindFormat("missing"); });
    const auto& message = FindFormat("message", "usa", 1, all);
    const auto& name = FindFormat("name", "usa", 1, all);
    std::vector tbytes{byte{1}, byte{0}};
    auto text = message.decode({tbytes});
    Require(message.encode(text) == tbytes && name.encode(name.decode({tbytes})) == tbytes, "text");
    Reject<std::invalid_argument>([&] { name.encode(text); });
    Reject<std::invalid_argument>([&] { FindFormat("emi").encode(text); });
    const auto& tim_fmt = FindFormat("tim");
    auto image = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {7}}});
    Require(tim_fmt.probe({image}) && tim_fmt.encode(tim_fmt.decode({image})) == image, "TIM");
    Reject([&] { tim_fmt.Validate({tbytes}); });
    Require(!ClassifyEntry({image, 99, 0}), "file signature selected an unknown EMI type");
    Require(ClassifyEntry({image, 3, 0}) == &FindFormat("vram-upload"), "TIM shadowed an upload");

    io::Vfs files;
    auto base = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {12}}});
    auto edit = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {34}}});
    files.Add(io::MakeMemoryMount({{"image.TIM", base}}).value());
    auto snapshot = files;
    auto overlay = files.Add(io::MakeMemoryMount({{"IMAGE.TIM;1", edit}}).value());
    auto decoded = DecodeAsset(files, "image.tim", edit.size(), tim_fmt);
    REQUIRE_MESSAGE((decoded && tim_fmt.encode(*decoded) == edit), "overlay priority");
    REQUIRE_MESSAGE(ReadAsset(snapshot, "image.tim", base.size()).value() == base, "snapshot");
    auto short_budget = ReadAsset(files, "image.tim", edit.size() - 1);
    REQUIRE_MESSAGE((!short_budget && short_budget.error() == io::VfsError::TooLarge), "limit ignored");
    auto missing = DecodeAsset(files, "absent", 32, tim_fmt);
    REQUIRE_MESSAGE((!missing && missing.error() == io::VfsError::NotFound), "lost mount error");
    REQUIRE_MESSAGE(files.Remove(overlay), "remove");
    REQUIRE_MESSAGE(tim_fmt.encode(*decoded) == edit, "borrowed a removed overlay");
    REQUIRE_MESSAGE(tim_fmt.encode(DecodeAsset(files, "image.tim", 100, tim_fmt).value()) == base, "restore");
    files.Add(io::MakeMemoryMount({{"image.tim", {byte{1}}}}).value());
    Reject([&] { [[maybe_unused]] const auto ignored = DecodeAsset(files, "image.tim", 100, tim_fmt); });
}

TEST_CASE("bof3_retail_str_and_xa") {
    std::vector<byte> xa(2336);
    xa[1] = xa[5] = byte{7};
    xa[2] = xa[6] = byte{0x64};
    xa[3] = xa[7] = byte{1};
    xa.back() = byte{0xce};
    auto sector = ParseXa(xa);
    Require(sector.channel == 7 && sector.coding == 1 && EncodeXa(sector) == xa, "XA subheader");
    Reject([&] { ParseXa(std::span(xa).first(2048)); });
    xa[4] = byte{1};
    Reject([&] { ParseXa(xa); });
    Reject([] { EncodeXa({1, 0, 0x66, 0, {}}); });
    Reject([] { EncodeXa({1, 0, 0x64, 2, {}}); });

    std::array<byte, 2328> data{};
    data[0] = byte{0x60};
    data[1] = data[2] = data[8] = byte{1};
    data[3] = byte{0x80};
    data[6] = byte{2};
    data[12] = byte{0xe4};
    data[13] = byte{7};
    data[16] = data[18] = byte{16};
    data[23] = data[35] = byte{0x38};
    data[26] = data[38] = byte{2};
    auto bytes = EncodeXa({1, 1, 0x42, 0x80, data});
    auto audio = EncodeXa({1, 1, 0x64, 0, {}});
    bytes.insert(bytes.end(), audio.begin(), audio.end());
    Reject([&] { ParseStr(bytes); });
    data[4] = byte{1};
    data[35] = byte{0xaa};
    auto last = EncodeXa({1, 1, 0xc2, 0x80, data});
    bytes.insert(bytes.end(), last.begin(), last.end());
    auto movie = ParseStr(bytes);
    auto frame = movie.FrameBytes(0);
    Require(frame.size() == 2020 && frame.back() == byte{0xaa} && EncodeStr(movie) == bytes, "STR frame or padding");
    for (i32 pos : {8, 21, 43, 2 * 2336 + 12, 2 * 2336 + 24}) {
        auto bad = bytes;
        bad[pos] ^= byte{1};
        Reject([&] { ParseStr(bad); });
    }
}

TEST_CASE("bof3_retail_golden" * doctest::skip(GoldenDir() == nullptr)) {
    const std::filesystem::path root = GoldenDir();
    CheckGoldenMemcard(root);
    CheckGoldenAssets(root);
}

TEST_CASE("bof3_retail_disc_corpus" * doctest::skip(DiscDirectory() == nullptr)) {
    const auto& bin = OpenDisc();
    CheckRetailGameTables(bin);

    const auto& actor_fmt = FindFormat("area-actors");
    usize actor_count = 0;
    Archives(bin, [&](EmiArchive& archive) {
        const auto before = actor_count;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (!actor_fmt.probe(input)) continue;
            auto decoded = actor_fmt.decode(input);
            auto script = std::ranges::find(archive.entries, 0x800d3800u, &EmiEntry::ram_ptr);
            Require(script != archive.entries.end(), "missing area script");
            std::any_cast<const ActorTable&>(decoded).ValidateSections(ParseScript(script->payload).Sections().size());
            entry.payload = actor_fmt.encode(decoded);
            ++actor_count;
        }
        return before != actor_count;
    });
    Require(actor_count == 200, "actor coverage");

    usize tiles = 0;
    usize cues = 0;
    usize msgs = 0;
    usize mod_bytes = 0;
    usize slots = 0;
    usize clips = 0;
    usize res_bytes = 0;
    Entries<AreaMap>(bin, "area-map", 200, [&](const AreaMap& map) {
        Require(map.Layout().tiles.size() == map.Layout().width * map.Layout().height, "map dimensions");
        tiles += map.Layout().tiles.size();
    });
    Require(tiles == 1263531, "map tile coverage");
    Entries<CellGrid>(bin, "area-cells", 191, [](const CellGrid&) {});
    Entries<CueTable>(bin, "cues", 904, [&](const CueTable& table) { cues += table.records.size(); });
    Require(cues == 8608, "cue coverage");
    Entries<EncounterBlock>(bin, "area-encounters", 200,
                            [](const EncounterBlock& b) { Require(b.tail.empty(), "unexpected encounter suffix"); });
    Entries<FontSheet>(bin, "font", 2, [](const FontSheet&) {}, LocalizationFormats());
    Entries<MessageTable>(bin, "area-message", 200, [&](const MessageTable& t) {
        for (const auto& m : t.messages) {
            Require(sdk::l10n::EncodeText(sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Message, m)) == m,
                    "message tokens");
            ++msgs;
        }
    });
    Require(msgs == 11336, "area message coverage");
    std::set<u32> aux_ids;
    Entries<ModuleImage>(bin, "area-aux", 9, [&](const ModuleImage& img) { aux_ids.insert(img.id); });
    Require(aux_ids.size() == 9 && *aux_ids.begin() == 252 && *aux_ids.rbegin() == 260, "auxiliary module IDs");
    Entries<ModuleImage>(bin, "code", 548, [&](const ModuleImage& img) { mod_bytes += 4 + img.body.size(); });
    Require(mod_bytes == 14694370, "code image extent");
    Entries<PackedSprite>(bin, "packed-sprite", 65, [&](const PackedSprite& ps) {
        Require(ps.Sprite().Sections().size() == 3, "missing sprite sections");
        for (const auto& sec : ps.Sprite().Sections()) {
            slots += sec.animation_slots.size();
            clips += sec.animations.size();
        }
    });
    Require(slots == 6558 && clips == 6554, "shared animations");
    Entries<Reserve>(bin, "reserve", 53, [&](Reserve r) { res_bytes += r.size; });
    Require(res_bytes == 765896, "reserved extents");
}

TEST_CASE("bof3_retail_disc_media_and_dispatch" * doctest::skip(DiscDirectory() == nullptr)) {
    const auto& bin = OpenDisc();
    usize first = 0;
    usize second = 0;
    usize sections = 0;
    usize records = 0;
    usize past = 0;
    usize empty = 0;
    usize scores = 0;
    usize seq_bytes = 0;
    Entries<ResourceTable>(bin, "resources", 44, [&](const ResourceTable& t) {
        first += t.first.messages.size();
        second += t.second.messages.size();
    });
    Require(first == 6228 && second == 19624, "resource record coverage");
    auto inspect_script = [&](const ScriptTable& script) {
        for (const auto& sec : script.Sections()) {
            ++sections;
            records += sec.records.size();
            for (const auto& clip : sec.records) {
                if (!clip) {
                    ++empty;
                    continue;
                }
                past += std::ranges::count_if(clip->steps,
                                              [&](auto s) { return s.delay < 128 && s.target == clip->frames.size(); });
            }
        }
    };
    Entries<ScriptTable>(bin, "area-script", 200, inspect_script);
    Entries<ScriptTable>(bin, "battle-script", 42, inspect_script);
    Entries<ScriptTable>(bin, "bmagic-script", 40, inspect_script);
    Require(sections == 2546 && records == 15145 && empty == 23 && past == 88, "script table coverage");
    Entries<SequencePackage>(bin, "sep", 119, [&](const SequencePackage& pkg) {
        scores += pkg.sequences.size();
        for (const auto& s : pkg.sequences) seq_bytes += s.score.size();
    });
    Require(scores == 476 && seq_bytes == 1829401, "SEQ coverage");

    usize sp_sections = 0;
    usize sp_sheets = 0;
    usize sp_anims = 0;
    usize sp_frames = 0;
    usize sp_records = 0;
    Entries<SpriteData>(bin, "raw-sprite", 76, [&](const SpriteData& sp) {
        for (const auto& sec : sp.Sections()) {
            ++sp_sections;
            sp_sheets += sec.sheets.size();
            sp_anims += sec.animations.size();
            sp_records += sec.records.size();
            for (const auto& c : sec.animations) sp_frames += c.frames.size();
        }
    });
    Require(sp_sections == 78 && sp_sheets == 741 && sp_anims == 995 && sp_frames == 8142 && sp_records == 4382,
            "sprite record coverage");

    const auto& upload = FindFormat("vram-upload");
    const auto& palette = FindFormat("clut");
    u32 textures = 0;
    u32 palettes = 0;
    Archives(bin, [&](EmiArchive& archive) {
        const auto before = textures + palettes;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (upload.probe(input)) {
                auto decoded = upload.decode(input);
                auto tim = EncodeTim({TimMode::Direct15, {}, std::any_cast<const TextureData&>(decoded).image});
                entry.payload = EncodeTexture({entry.ram_ptr, DecodeTim(tim).image});
                Require(upload.encode(decoded) == entry.payload, "TIM and registry disagree");
                ++textures;
            } else if (palette.probe(input)) {
                entry.payload = palette.encode(palette.decode(input));
                ++palettes;
            }
        }
        return before != textures + palettes;
    });
    Require(textures == 593 && palettes == 620, "texture or palette coverage changed");

    CheckRetailVabPairs(bin);
    CheckRetailStrXaAndDispatch(bin);
}
