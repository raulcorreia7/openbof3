#include <bof3/content/retail/abilities.hpp>
#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/records.hpp>
#include <bof3/content/retail/resources.hpp>
#include <engine/base/bytes.hpp>

#include "retail_tables_internal.hpp"

#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace bof3::importer {
namespace {

using bof3::retail::ShopCategory;
using bof3::retail::usa_shops;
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

std::vector<Item> parse_items(ByteSpan payload) {
    if (payload.size() < usa_shops.offset) throw std::runtime_error("truncated USA item tables");
    std::vector<Item> items;
    for (u32 category = 0; category < kItemTables.size(); ++category) {
        const auto [start, stride] = kItemTables[category];
        const usize count = usa_shops.category_sizes[category];
        if (start + stride * count > usa_shops.offset ||
            catalog_name(payload.subspan(start, kItemNameBytes)) != "Nothing") {
            throw std::runtime_error("bad item table placement");
        }
        // Slot zero in each category denotes empty equipment or no item.
        for (u32 id = 1; id < count; ++id) {
            const auto row = payload.subspan(start + stride * id, stride);
            Item item{};
            item.name = catalog_name(row.first(kItemNameBytes));
            item.id = id;
            item.category = category;
            item.price = static_cast<i32>(core::load_le<u16>(row.data() + stride - 2u));
            // The final two words in every GAME record are the FIRST.EMI help reference and price.
            const auto reference = core::load_le<u16>(row.data() + stride - 4u);
            if (reference < kHelpRefBase) throw std::runtime_error("invalid item help reference");
            item.effect = reference - kHelpRefBase;
            if (category == std::to_underlying(ShopCategory::item)) {
                item.flags = std::to_integer<u32>(row[12]);
            } else if (category >= std::to_underlying(ShopCategory::weapon) &&
                       category <= std::to_underlying(ShopCategory::accessory)) {
                item.eligible = std::to_integer<u32>(row[12]);
                item.flags = std::to_integer<u32>(row[13]);
                item.slot = std::to_integer<u32>(row[14]);
            }
            if (category == std::to_underlying(ShopCategory::weapon)) {
                item.elements = std::to_integer<u32>(row[15]);
                item.agl = -std::to_integer<i32>(row[16]);
                item.pwr = static_cast<i32>(core::load_le<u16>(row.data() + 18u));
            } else if (category == std::to_underlying(ShopCategory::armor)) {
                item.agl = -std::to_integer<i32>(row[15]);
                item.def = static_cast<i32>(core::load_le<u16>(row.data() + 16u));
            } else if (category == std::to_underlying(ShopCategory::accessory)) {
                item.agl = -std::to_integer<i32>(row[15]);
            }
            apply_retail_equipment_modifiers(item);
            items.push_back(std::move(item));
        }
    }
    return items;
}

void lower_shops(ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    const auto shops = bof3::retail::parse_shops(payload);
    for (const auto& shop : shops.rows()) {
        PrototypeRecord rec{};
        rec.category = "shop";
        rec.id = "shop_" + std::to_string(counts.shops++);
        rec.numbers["stock_count"] = shop.count;
        for (usize i = 0; i < shop.count; ++i) {
            const auto& slot = shop.slots[i];
            rec.numbers["category_" + std::to_string(i)] = std::to_underlying(slot.category);
            rec.numbers["item_" + std::to_string(i)] = slot.index;
        }
        db.upsert(std::move(rec));
    }
}

void lower_items(ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    for (const auto& item : parse_items(payload)) {
        const bool equipment = item.category >= 1 && item.category <= 3;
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
        db.upsert(std::move(rec));
        // The last 24 accessories are the USA lure and fishing rod records.
        if (item.category == std::to_underlying(ShopCategory::accessory) && item.id >= kFirstFishingAccessoryId) {
            PrototypeRecord fish{};
            fish.category = "fishing";
            fish.id = "fish_" + std::to_string(counts.fishing_catalog++);
            fish.strings["name"] = item.name;
            fish.numbers["price"] = item.price;
            fish.numbers["index"] = item.id;
            db.upsert(std::move(fish));
        }
    }
}

std::vector<Ability> parse_spellbook(const CatalogSource& disc, ByteSpan payload) {
    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto resources = bof3::retail::parse_resources(entry(first, bof3::retail::usa_addresses.resources));
    const auto table = bof3::retail::parse_abilities(payload);
    std::vector<Ability> abilities;
    abilities.reserve(table.rows.size());
    for (const auto& row : table.rows) {
        const auto id = static_cast<u32>(abilities.size());
        // The last word references the help text bank in FIRST.EMI. Slot zero is blank.
        const u32 reference = core::load_le<u16>(row.reserved.data());
        if (reference < kHelpRefBase) throw std::runtime_error("invalid ability help reference");
        abilities.push_back(
            {catalog_name(row.name), id, row.cost, row.power, row.elements, row.type, row.flags, row.ability_flags,
             reference == kHelpRefBase ? Str{} : catalog_description(resources.second, reference - kHelpRefBase)});
    }
    return abilities;
}

void lower_abilities(const CatalogSource& disc, ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    const auto abilities = parse_spellbook(disc, payload);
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
        db.upsert(std::move(rec));
    }
}

} // namespace

std::vector<Ability> load_abilities(const CatalogSource& disc) {
    const auto game = read_archive(disc, "bin/etc/game.emi");
    return parse_spellbook(disc, entry(game, bof3::retail::usa_addresses.game));
}

std::vector<Item> load_items(const CatalogSource& disc) {
    const auto game = read_archive(disc, "bin/etc/game.emi");
    auto result = parse_items(entry(game, bof3::retail::usa_addresses.game));
    describe_items(disc, result);
    return result;
}

extern "C" bool engine_load_abilities(const char* source, std::vector<Ability>* out, Str* error) {
    return load_catalog(source, out, error, load_abilities);
}

extern "C" bool engine_load_items(const char* source, std::vector<Item>* items, Str* error) {
    return load_catalog(source, items, error, load_items);
}

Expected<RetailTableCounts, Str> lower_retail_tables_to_prototypes(const DiscSource& disc, PrototypeDb& out_db) {
    RetailTableCounts counts{};
    try {
        const auto game = read_archive(disc, "bin/etc/game.emi");
        const auto payload = entry(game, bof3::retail::usa_addresses.game);
        lower_items(payload, out_db, counts);
        lower_shops(payload, out_db, counts);
        lower_abilities(disc, payload, out_db, counts);
        lower_encounters(disc, out_db, counts);
        lower_party_catalog(disc, out_db);
        counts.masters = out_db.count("master");
        counts.dragon_genes = out_db.count("dragon_gene");
    } catch (const std::exception& err) {
        return std::unexpected(Str("retail tables: ") + err.what());
    }

    return counts;
}

} // namespace bof3::importer
