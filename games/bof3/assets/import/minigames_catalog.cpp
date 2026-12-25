#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "catalog.hpp"

#include <array>

namespace bof3::assets::import {
namespace {
using bof3::assets::formats::kUsaAddresses;
using sim::PrototypeDb;
using sim::PrototypeRecord;

constexpr usize kFairiesMinSize = 0x3d1cu;
constexpr usize kFairyTableOffset = 0x3b00u;
constexpr usize kFairyCount = 60u;
constexpr usize kFairyStride = 9u;
constexpr usize kFairyNameBytes = 5u;
constexpr usize kExpeditionCount = 3u;
constexpr usize kExpeditionSlots = 16u;
constexpr usize kExpeditionTableOffset = 0x3a18u;
constexpr usize kExpeditionStride = 32u;
constexpr usize kCasinoMinSize = 0xa160u;
constexpr usize kVillageGiftCount = 20u;
constexpr usize kVillageGiftOffset = 0x48u;
constexpr usize kVillageGiftStride = 4u;
constexpr usize kNumbersPrizeCount = 48u;
constexpr usize kNumbersPrizeOffset = 0xa100u;
constexpr usize kNumbersPrizeStride = 2u;
constexpr usize kVillageMenuMinSize = 0x41d4u;
constexpr usize kVillageMenuCount = 20u;
constexpr usize kVillageMenuOffset = 0x4134u;
constexpr usize kVillageMenuStride = 8u;
constexpr usize kVillageMenuModule = 4u;
constexpr usize kVillageDataModule = 5u;
constexpr usize kGiftCategoryOffset = 3u;

constexpr std::array<u32, 33> kVillageTextSlots{62,  64,  66,  71,  74,  75,  78,  84,  88,  92,  93,
                                                106, 108, 146, 148, 153, 155, 156, 157, 162, 164, 166,
                                                167, 168, 169, 172, 173, 174, 179, 221, 222, 223, 224};
constexpr std::array<u32, 13> kShisuTextSlots{42, 43, 44, 45, 46, 47, 48, 49, 51, 53, 57, 60, 61};
constexpr std::array<u32, 6> kDesertTextSlots{0, 5, 6, 7, 19, 20};

void Fairies(ByteSpan village, PrototypeDb& db) {
    // COMMU00 has 60 five-glyph names, each followed by four aptitude grades.
    constexpr auto kGrades = std::to_array<cstr>({"hunting", "strength", "business", "intelligence"});
    if (village.size() < kFairiesMinSize) throw std::runtime_error("truncated village records");
    for (u32 i = 0; i < kFairyCount; ++i) {
        const auto row = village.subspan(kFairyTableOffset + i * kFairyStride, kFairyStride);
        PrototypeRecord fairy;
        fairy.category = "fairy";
        fairy.id = std::to_string(i);
        auto name = CatalogName(row.first(kFairyNameBytes));
        name.erase(name.find_last_not_of(' ') + 1);
        fairy.strings["name"] = std::move(name);
        for (usize j = 0; j < kGrades.size(); ++j)
            fairy.numbers[kGrades[j]] = std::to_integer<u32>(row[kFairyNameBytes + j]);
        db.Upsert(std::move(fairy));
    }
    // Daytrip, Nearby and Distant each draw from sixteen (item, category) pairs.
    for (u32 i = 0; i < kExpeditionCount; ++i) {
        PrototypeRecord expedition;
        expedition.category = "expedition";
        expedition.id = std::to_string(i);
        for (u32 j = 0; j < kExpeditionSlots; ++j) {
            const usize p = kExpeditionTableOffset + i * kExpeditionStride + j * 2;
            expedition.numbers["item_" + std::to_string(j)] = std::to_integer<u32>(village[p]);
            expedition.numbers["category_" + std::to_string(j)] = std::to_integer<u32>(village[p + 1]);
        }
        db.Upsert(std::move(expedition));
    }
}

void Prizes(ByteSpan village, ByteSpan casino, PrototypeDb& db) {
    // COMMU00 has twenty thresholds with item/category pairs. COMMU02 has two
    // difficulty tables, each offering three rewards for each of the eight tries.
    if (casino.size() < kCasinoMinSize) throw std::runtime_error("truncated casino prizes");
    for (u32 i = 0; i < kVillageGiftCount; ++i) {
        const auto row = village.subspan(kVillageGiftOffset + kVillageGiftStride * i, kVillageGiftStride);
        PrototypeRecord gift;
        gift.category = "village_gift";
        gift.id = std::to_string(i);
        gift.numbers["threshold"] = core::LoadLe<u16>(row.data());
        gift.numbers["item"] = std::to_integer<u32>(row[2]);
        gift.numbers["category"] = std::to_integer<u32>(row[kGiftCategoryOffset]);
        db.Upsert(std::move(gift));
    }
    for (u32 i = 0; i < kNumbersPrizeCount; ++i) {
        const auto row = casino.subspan(kNumbersPrizeOffset + kNumbersPrizeStride * i, kNumbersPrizeStride);
        PrototypeRecord prize;
        prize.category = "numbers_prize";
        prize.id = std::to_string(i);
        prize.numbers["item"] = std::to_integer<u32>(row[0]);
        prize.numbers["category"] = std::to_integer<u32>(row[1]);
        db.Upsert(std::move(prize));
    }
}

void VillageMenu(ByteSpan menu, PrototypeDb& db) {
    if (menu.size() < kVillageMenuMinSize) throw std::runtime_error("truncated village menu");
    for (u32 i = 0; i < kVillageMenuCount; ++i) {
        PrototypeRecord job;
        job.category = "village_menu";
        job.id = std::to_string(i);
        job.strings["name"] =
            CatalogName(menu.subspan(kVillageMenuOffset + i * kVillageMenuStride, kVillageMenuStride));
        db.Upsert(std::move(job));
    }
}

void Text(const CatalogSource& disc, PrototypeDb& db, StrView path, StrView category, Span<const u32> slots) {
    const auto area = ReadArchive(disc, path);
    const auto table = bof3::assets::formats::ParseMessages(Entry(area, kUsaAddresses.messages));
    for (const auto i : slots) {
        PrototypeRecord rec;
        rec.category = category;
        rec.id = std::to_string(i);
        rec.strings["text"] = CatalogDescription(table, i);
        db.Upsert(std::move(rec));
    }
}
} // namespace

void LowerMinigamesCatalog(const CatalogSource& disc, PrototypeDb& db) {
    const auto village = ReadArchive(disc, "bin/etc/commu00.emi");
    const auto menu = ReadArchive(disc, "bin/etc/commu01.emi");
    Fairies(Entry(village, kUsaAddresses.modules[kVillageDataModule]), db);
    VillageMenu(Entry(menu, kUsaAddresses.modules[kVillageMenuModule]), db);
    const auto casino = ReadArchive(disc, "bin/etc/commu02.emi");
    Prizes(Entry(village, kUsaAddresses.modules[kVillageDataModule]),
           Entry(casino, kUsaAddresses.modules[kVillageMenuModule]), db);
    Text(disc, db, "bin/world04/area175.emi", "village_text", kVillageTextSlots);
    Text(disc, db, "bin/world03/area130.emi", "shisu_text", kShisuTextSlots);
    Text(disc, db, "bin/world04/area189.emi", "desert_text", kDesertTextSlots);
}
} // namespace bof3::assets::import
