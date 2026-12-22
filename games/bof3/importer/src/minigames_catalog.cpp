#include <bof3/content/retail/addresses.hpp>
#include <engine/base/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "catalog.hpp"

#include <array>

namespace bof3::importer {
namespace {
using bof3::retail::kUsaAddresses;
using sim::PrototypeDb;
using sim::PrototypeRecord;

void Fairies(ByteSpan village, PrototypeDb& db) {
    // COMMU00 has 60 five-glyph names, each followed by four aptitude grades.
    constexpr auto kGrades = std::to_array<cstr>({"hunting", "strength", "business", "intelligence"});
    if (village.size() < 0x3d1c) throw std::runtime_error("truncated village records");
    for (u32 i = 0; i < 60; ++i) {
        const auto row = village.subspan(0x3b00 + i * 9, 9);
        PrototypeRecord fairy;
        fairy.category = "fairy";
        fairy.id = std::to_string(i);
        auto name = CatalogName(row.first(5));
        name.erase(name.find_last_not_of(' ') + 1);
        fairy.strings["name"] = std::move(name);
        for (usize j = 0; j < kGrades.size(); ++j) fairy.numbers[kGrades[j]] = std::to_integer<u32>(row[5 + j]);
        db.Upsert(std::move(fairy));
    }
    // Daytrip, Nearby and Distant each draw from sixteen (item, category) pairs.
    for (u32 i = 0; i < 3; ++i) {
        PrototypeRecord expedition;
        expedition.category = "expedition";
        expedition.id = std::to_string(i);
        for (u32 j = 0; j < 16; ++j) {
            const usize p = 0x3a18 + i * 32 + j * 2;
            expedition.numbers["item_" + std::to_string(j)] = std::to_integer<u32>(village[p]);
            expedition.numbers["category_" + std::to_string(j)] = std::to_integer<u32>(village[p + 1]);
        }
        db.Upsert(std::move(expedition));
    }
}

void Prizes(ByteSpan village, ByteSpan casino, PrototypeDb& db) {
    // COMMU00 has twenty thresholds with item/category pairs. COMMU02 has two
    // difficulty tables, each offering three rewards for each of the eight tries.
    if (casino.size() < 0xa160) throw std::runtime_error("truncated casino prizes");
    for (u32 i = 0; i < 20; ++i) {
        const auto row = village.subspan(0x48 + 4 * i, 4);
        PrototypeRecord gift;
        gift.category = "village_gift";
        gift.id = std::to_string(i);
        gift.numbers["threshold"] = core::LoadLe<u16>(row.data());
        gift.numbers["item"] = std::to_integer<u32>(row[2]);
        gift.numbers["category"] = std::to_integer<u32>(row[3]);
        db.Upsert(std::move(gift));
    }
    for (u32 i = 0; i < 48; ++i) {
        const auto row = casino.subspan(0xa100 + 2 * i, 2);
        PrototypeRecord prize;
        prize.category = "numbers_prize";
        prize.id = std::to_string(i);
        prize.numbers["item"] = std::to_integer<u32>(row[0]);
        prize.numbers["category"] = std::to_integer<u32>(row[1]);
        db.Upsert(std::move(prize));
    }
}

void VillageMenu(ByteSpan menu, PrototypeDb& db) {
    if (menu.size() < 0x41d4) throw std::runtime_error("truncated village menu");
    for (u32 i = 0; i < 20; ++i) {
        PrototypeRecord job;
        job.category = "village_menu";
        job.id = std::to_string(i);
        job.strings["name"] = CatalogName(menu.subspan(0x4134 + i * 8, 8));
        db.Upsert(std::move(job));
    }
}

void Text(const CatalogSource& disc, PrototypeDb& db, StrView path, StrView category,
          std::initializer_list<u32> slots) {
    const auto area = ReadArchive(disc, path);
    const auto table = bof3::retail::ParseMessages(Entry(area, kUsaAddresses.messages));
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
    Fairies(Entry(village, kUsaAddresses.modules[5]), db);
    VillageMenu(Entry(menu, kUsaAddresses.modules[4]), db);
    const auto casino = ReadArchive(disc, "bin/etc/commu02.emi");
    Prizes(Entry(village, kUsaAddresses.modules[5]), Entry(casino, kUsaAddresses.modules[4]), db);
    Text(disc, db, "bin/world04/area175.emi", "village_text",
         {62,  64,  66,  71,  74,  75,  78,  84,  88,  92,  93,  106, 108, 146, 148, 153, 155,
          156, 157, 162, 164, 166, 167, 168, 169, 172, 173, 174, 179, 221, 222, 223, 224});
    Text(disc, db, "bin/world03/area130.emi", "shisu_text", {42, 43, 44, 45, 46, 47, 48, 49, 51, 53, 57, 60, 61});
    Text(disc, db, "bin/world04/area189.emi", "desert_text", {0, 5, 6, 7, 19, 20});
}
} // namespace bof3::importer
