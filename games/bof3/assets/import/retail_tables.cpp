#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <engine/core/bytes.hpp>

#include "retail_tables_internal.hpp"

#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::kUsaShops;
using bof3::assets::formats::ShopCategory;
using sim::PrototypeDb;
using sim::PrototypeRecord;

constexpr u32 kHelpRefBase = 0x4000u;
constexpr usize kItemNameBytes = 12u;
constexpr u32 kFirstFishingAccessoryId = 28u;
constexpr usize kGameHeaderBytes = 0x800u;

// The five contiguous tables end at the first shop. Offsets are relative to the GAME entry payload.
struct ItemTableLayout {
    usize start;
    usize stride;
};

constexpr std::array<ItemTableLayout, 5> kItemTables{{
    {0x33964u - kGameHeaderBytes, 18u},
    {0x340dcu - kGameHeaderBytes, 24u},
    {0x348a4u - kGameHeaderBytes, 22u},
    {0x34e7cu - kGameHeaderBytes, 20u},
    {0x33fdcu - kGameHeaderBytes, 16u},
}};

constexpr usize kItemFlagsOffset = 12u;
constexpr usize kEquipFlagsOffset = 13u;
constexpr usize kEquipSlotOffset = 14u;
constexpr usize kEquipElementOffset = 15u;
constexpr usize kEquipAglOffset = 16u;
constexpr usize kWeaponPwrOffset = 18u;
constexpr usize kArmorDefOffset = 16u;
constexpr usize kHelpRefTailOffset = 4u;
constexpr u32 kEquipmentCategoryMax = 3u;

std::vector<Item> ParseItems(ByteSpan payload) {
    if (payload.size() < kUsaShops.offset) throw std::runtime_error("truncated USA item tables");
    std::vector<Item> items;
    for (u32 category = 0; category < kItemTables.size(); ++category) {
        const auto [start, stride] = kItemTables[category];
        const usize count = kUsaShops.category_sizes[category];
        if (start + stride * count > kUsaShops.offset ||
            CatalogName(payload.subspan(start, kItemNameBytes)) != "Nothing") {
            throw std::runtime_error("bad item table placement");
        }
        // Slot zero in each category denotes empty equipment or no item.
        for (u32 id = 1; id < count; ++id) {
            const auto row = payload.subspan(start + stride * id, stride);
            Item item{};
            item.name = CatalogName(row.first(kItemNameBytes));
            item.id = id;
            item.category = category;
            item.price = static_cast<i32>(core::LoadLe<u16>(row.data() + stride - 2u));
            // The final two words in every GAME record are the FIRST.EMI help reference and price.
            const auto reference = core::LoadLe<u16>(row.data() + stride - kHelpRefTailOffset);
            if (reference < kHelpRefBase) throw std::runtime_error("invalid item help reference");
            item.effect = reference - kHelpRefBase;
            if (category == std::to_underlying(ShopCategory::Item)) {
                item.flags = std::to_integer<u32>(row[kItemFlagsOffset]);
            } else if (category >= std::to_underlying(ShopCategory::Weapon) &&
                       category <= std::to_underlying(ShopCategory::Accessory)) {
                item.eligible = std::to_integer<u32>(row[kItemFlagsOffset]);
                item.flags = std::to_integer<u32>(row[kEquipFlagsOffset]);
                item.slot = std::to_integer<u32>(row[kEquipSlotOffset]);
            }
            if (category == std::to_underlying(ShopCategory::Weapon)) {
                item.elements = std::to_integer<u32>(row[kEquipElementOffset]);
                item.agl = -std::to_integer<i32>(row[kEquipAglOffset]);
                item.pwr = static_cast<i32>(core::LoadLe<u16>(row.data() + kWeaponPwrOffset));
            } else if (category == std::to_underlying(ShopCategory::Armor)) {
                item.agl = -std::to_integer<i32>(row[kEquipElementOffset]);
                item.def = static_cast<i32>(core::LoadLe<u16>(row.data() + kArmorDefOffset));
            } else if (category == std::to_underlying(ShopCategory::Accessory)) {
                item.agl = -std::to_integer<i32>(row[kEquipElementOffset]);
            }
            ApplyRetailEquipmentModifiers(item);
            items.push_back(std::move(item));
        }
    }
    return items;
}

void LowerShops(ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    const auto shops = bof3::assets::formats::ParseShops(payload);
    for (const auto& shop : shops.GetRows()) {
        PrototypeRecord rec{};
        rec.category = "shop";
        rec.id = "shop_" + std::to_string(counts.shops++);
        rec.numbers["stock_count"] = shop.count;
        for (usize i = 0; i < shop.count; ++i) {
            const auto& slot = shop.slots[i];
            rec.numbers["category_" + std::to_string(i)] = std::to_underlying(slot.category);
            rec.numbers["item_" + std::to_string(i)] = slot.index;
        }
        db.Upsert(std::move(rec));
    }
}

void LowerItems(ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    for (const auto& item : ParseItems(payload)) {
        const bool equipment = item.category >= 1 && item.category <= kEquipmentCategoryMax;
        PrototypeRecord rec{};
        rec.category = equipment ? "equipment" : "item";
        rec.id = equipment ? "equip_" + std::to_string(counts.equipment++) : "item_" + std::to_string(counts.items++);
        rec.strings["name"] = item.name;
        rec.numbers["index"] = item.id;
        rec.numbers["category"] = item.category;
        rec.numbers["price"] = item.price;
        rec.numbers["pwr_bonus"] = item.pwr;
        rec.numbers["def_bonus"] = item.def;
        rec.numbers["agl_bonus"] = item.agl;
        rec.numbers["intl_bonus"] = item.intl;
        rec.numbers["elements"] = item.elements;
        rec.numbers["flags"] = item.flags;
        db.Upsert(std::move(rec));
        // The last 24 accessories are the USA lure and fishing rod records.
        if (item.category == std::to_underlying(ShopCategory::Accessory) && item.id >= kFirstFishingAccessoryId) {
            PrototypeRecord fish{};
            fish.category = "fishing";
            fish.id = "fish_" + std::to_string(counts.fishing_catalog++);
            fish.strings["name"] = item.name;
            fish.numbers["price"] = item.price;
            fish.numbers["index"] = item.id;
            db.Upsert(std::move(fish));
        }
    }
}

std::vector<Ability> ParseSpellbook(const CatalogSource& disc, ByteSpan payload) {
    const auto first = ReadArchive(disc, "bin/etc/first.emi");
    const auto resources =
        bof3::assets::formats::ParseResources(Entry(first, bof3::assets::formats::kUsaAddresses.resources));
    const auto table = bof3::assets::formats::ParseAbilities(payload);
    std::vector<Ability> abilities;
    abilities.reserve(table.rows.size());
    for (const auto& row : table.rows) {
        const auto id = static_cast<u32>(abilities.size());
        // The last word references the help text bank in FIRST.EMI. Slot zero is blank.
        const u32 reference = core::LoadLe<u16>(row.reserved.data());
        if (reference < kHelpRefBase) throw std::runtime_error("invalid ability help reference");
        abilities.push_back(
            {CatalogName(row.name), id, row.cost, row.power, row.elements, row.type, row.flags, row.ability_flags,
             reference == kHelpRefBase ? Str{} : CatalogDescription(resources.second, reference - kHelpRefBase)});
    }
    return abilities;
}

void LowerAbilities(const CatalogSource& disc, ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    const auto abilities = ParseSpellbook(disc, payload);
    counts.abilities = abilities.size();
    for (const auto& ability : abilities) {
        PrototypeRecord rec{};
        rec.category = "ability";
        rec.id = "ability_" + std::to_string(ability.id);
        rec.strings["name"] = ability.name;
        rec.strings["description"] = ability.description;
        rec.numbers["index"] = ability.id;
        rec.numbers["ap_cost"] = ability.cost;
        rec.numbers["power"] = ability.power;
        rec.numbers["elements"] = ability.elements;
        rec.numbers["type"] = ability.type;
        rec.numbers["flags"] = ability.flags;
        rec.numbers["ability_flags"] = ability.ability_flags;
        db.Upsert(std::move(rec));
    }
}

} // namespace

std::vector<Ability> LoadAbilities(const CatalogSource& disc) {
    const auto game = ReadArchive(disc, "bin/etc/game.emi");
    return ParseSpellbook(disc, Entry(game, bof3::assets::formats::kUsaAddresses.game));
}

std::vector<Item> LoadItems(const CatalogSource& disc) {
    const auto game = ReadArchive(disc, "bin/etc/game.emi");
    auto result = ParseItems(Entry(game, bof3::assets::formats::kUsaAddresses.game));
    DescribeItems(disc, result);
    return result;
}

extern "C" bool engine_load_abilities(const char* source, std::vector<Ability>* out, Str* error) {
    return LoadCatalog(source, out, error, LoadAbilities);
}

extern "C" bool engine_load_items(const char* source, std::vector<Item>* items, Str* error) {
    return LoadCatalog(source, items, error, LoadItems);
}

Expected<RetailTableCounts, Str> LowerRetailTablesToPrototypes(const DiscSource& disc, PrototypeDb& out_db) {
    RetailTableCounts counts{};
    try {
        const auto game = ReadArchive(disc, "bin/etc/game.emi");
        const auto payload = Entry(game, bof3::assets::formats::kUsaAddresses.game);
        LowerItems(payload, out_db, counts);
        LowerShops(payload, out_db, counts);
        LowerAbilities(disc, payload, out_db, counts);
        LowerEncounters(disc, out_db, counts);
        LowerPartyCatalog(disc, out_db);
        counts.masters = out_db.Count("master");
        counts.dragon_genes = out_db.Count("dragon_gene");
    } catch (const std::exception& err) {
        return std::unexpected(Str("retail tables: ") + err.what());
    }

    return counts;
}

} // namespace bof3::assets::import
