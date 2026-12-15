#include <bof3/legacy/retail_tables.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/records.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace bof3::legacy {

using engine::sim::PrototypeDb;
using engine::sim::PrototypeRecord;

namespace {

constexpr usize kPs1McBlockBytes = 8192u;
constexpr std::array<char, 8> kPs1McMagic{'B', 'O', 'F', '3', 'M', 'C', '0', '1'};

[[nodiscard]] u32 read_u32_le(const byte* p) noexcept {
    return static_cast<u32>(std::to_integer<u8>(p[0])) | (static_cast<u32>(std::to_integer<u8>(p[1])) << 8u) |
           (static_cast<u32>(std::to_integer<u8>(p[2])) << 16u) | (static_cast<u32>(std::to_integer<u8>(p[3])) << 24u);
}

void write_u32_le(byte* p, u32 v) noexcept {
    p[0] = static_cast<byte>(v & 0xFFu);
    p[1] = static_cast<byte>((v >> 8u) & 0xFFu);
    p[2] = static_cast<byte>((v >> 16u) & 0xFFu);
    p[3] = static_cast<byte>((v >> 24u) & 0xFFu);
}

[[nodiscard]] u8 xor_checksum(ByteSpan span) noexcept {
    u8 acc = 0;
    for (const byte b : span) {
        acc ^= std::to_integer<u8>(b);
    }
    return acc;
}

using content::retail::ShopCategory;
using content::retail::usa_shops;
using engine::sim::AreaItem;

u32 word(ByteSpan bytes, usize offset) {
    return std::to_integer<u32>(bytes[offset]) | (std::to_integer<u32>(bytes[offset + 1]) << 8u);
}

// The five contiguous tables end at the first shop. Offsets are relative to the GAME entry payload.
std::vector<AreaItem> parse_items(ByteSpan payload) {
    struct Table {
        usize start, stride;
    };
    static constexpr std::array<Table, 5> tables{{{0x33964 - 0x800, 18},
                                                  {0x340dc - 0x800, 24},
                                                  {0x348a4 - 0x800, 22},
                                                  {0x34e7c - 0x800, 20},
                                                  {0x33fdc - 0x800, 16}}};
    if (payload.size() < usa_shops.offset) throw std::runtime_error("truncated USA item tables");
    std::vector<AreaItem> items;
    for (u32 category = 0; category < tables.size(); ++category) {
        const auto [start, stride] = tables[category];
        const usize count = usa_shops.category_sizes[category];
        if (start + stride * count > usa_shops.offset || catalog_name(payload.subspan(start, 12)) != "Nothing")
            throw std::runtime_error("bad item table placement");
        // Slot zero in each category denotes empty equipment or no item.
        for (u32 id = 1; id < count; ++id) {
            const auto row = payload.subspan(start + stride * id, stride);
            AreaItem item{};
            item.name = catalog_name(row.first(12));
            item.id = id;
            item.category = category;
            item.price = static_cast<i32>(word(row, stride - 2));
            if (category == std::to_underlying(ShopCategory::weapon)) {
                item.pwr = static_cast<i32>(word(row, 18));
                item.agl = -std::to_integer<i32>(row[16]);
            } else if (category == std::to_underlying(ShopCategory::armor)) {
                item.def = static_cast<i32>(word(row, 16));
                item.agl = -std::to_integer<i32>(row[15]);
            }
            items.push_back(std::move(item));
        }
    }
    return items;
}

void lower_shops(ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
    const auto shops = content::retail::parse_shops(payload);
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
        db.upsert(std::move(rec));
        // The last 24 accessories are the USA lure and fishing rod records.
        if (item.category == std::to_underlying(ShopCategory::accessory) && item.id >= 28) {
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

void lower_encounters(const DiscCueReader& disc, PrototypeDb& db, RetailTableCounts& counts) {
    for (const auto& file : disc.list_files(".emi")) {
        if (!file.path.contains("/area")) continue;
        const auto archive = read_archive(disc, file.path);
        const auto block = content::retail::parse_encounters(entry(archive, content::retail::usa_addresses.encounters));
        ++counts.emi_archives_scanned;
        for (const auto& encounter : block.encounters) {
            if (!encounter.rate) continue;
            PrototypeRecord rec{};
            rec.category = "encounter";
            rec.id = "enc_" + std::to_string(counts.encounters++);
            rec.numbers["rate"] = encounter.rate;
            rec.strings["area"] = file.path;
            db.upsert(std::move(rec));
        }
        for (const auto& enemy : block.enemies) {
            if (!enemy.hp) continue;
            PrototypeRecord rec{};
            rec.category = "enemy";
            rec.id = "enemy_" + std::to_string(counts.enemies++);
            rec.numbers["hp"] = enemy.hp;
            rec.numbers["pwr"] = enemy.power;
            rec.numbers["def"] = enemy.defense;
            rec.numbers["xp"] = enemy.experience;
            rec.numbers["zenny"] = enemy.zenny;
            rec.strings["area"] = file.path;
            db.upsert(std::move(rec));
        }
    }
}

} // namespace

extern "C" bool engine_load_items(const char* source, std::vector<AreaItem>* items, Str* error) {
    return load_catalog(source, items, error, [](const DiscCueReader& disc) {
        const auto game = read_archive(disc, "bin/etc/game.emi");
        return parse_items(entry(game, content::retail::usa_addresses.game));
    });
}

Expected<RetailTableCounts, Str> lower_retail_tables_to_prototypes(const DiscCueReader& disc, PrototypeDb& out_db) {
    RetailTableCounts counts{};
    try {
        const auto game = read_archive(disc, "bin/etc/game.emi");
        const auto payload = entry(game, content::retail::usa_addresses.game);
        lower_items(payload, out_db, counts);
        lower_shops(payload, out_db, counts);
        lower_encounters(disc, out_db, counts);
        const auto table = content::retail::parse_abilities(payload);
        for (usize i = 0; i < table.rows.size(); ++i) {
            const auto& row = table.rows[i];
            PrototypeRecord rec{};
            rec.category = "ability";
            rec.id = "ability_" + std::to_string(i);
            rec.numbers["ap_cost"] = static_cast<f64>(row.cost);
            rec.numbers["power"] = static_cast<f64>(row.power);
            rec.numbers["elements"] = static_cast<f64>(row.elements);
            rec.numbers["type"] = static_cast<f64>(row.type);
            out_db.upsert(std::move(rec));
            ++counts.abilities;
        }
    } catch (const std::exception& err) {
        return std::unexpected(Str("retail tables: ") + err.what());
    }

    // Canonical game identifiers used by script packs.
    static constexpr std::array<StrView, 12> kRetailMasters = {
        "bunyan", "mygas", "dlonzo", "yggdrasil", "fahl", "durandal",
        "hachio", "bais",  "lang",   "giotto",    "deis", "ladon",
    };
    for (usize i = 0; i < kRetailMasters.size(); ++i) {
        PrototypeRecord rec{};
        rec.category = "master";
        rec.id = Str(kRetailMasters[i]);
        rec.numbers["index"] = static_cast<f64>(i);
        out_db.upsert(std::move(rec));
    }
    counts.masters = kRetailMasters.size();

    static constexpr std::array<StrView, 18> kRetailGenes = {
        "flame", "frost",   "thunder", "shadow",   "radiance", "force",   "eldritch", "miracle",  "gross",
        "thorn", "reverse", "mutant",  "defender", "trance",   "failure", "infinity", "question", "fusion",
    };
    for (usize i = 0; i < kRetailGenes.size(); ++i) {
        PrototypeRecord rec{};
        rec.category = "dragon_gene";
        rec.id = Str(kRetailGenes[i]);
        rec.numbers["index"] = static_cast<f64>(i);
        out_db.upsert(std::move(rec));
    }
    counts.dragon_genes = kRetailGenes.size();

    return counts;
}

std::vector<byte> encode_synthetic_ps1_mc_block(const Ps1MemoryCardImport& data) {
    std::vector<byte> block(kPs1McBlockBytes, byte{0});
    std::memcpy(block.data(), kPs1McMagic.data(), kPs1McMagic.size());
    write_u32_le(block.data() + 8u, static_cast<u32>(std::clamp<i64>(data.zenny, 0, 9999999)));
    write_u32_le(block.data() + 12u, data.hero_level);
    write_u32_le(block.data() + 16u, static_cast<u32>(std::max<i64>(1, data.hero_hp)));
    write_u32_le(block.data() + 20u, static_cast<u32>(std::max<i64>(1, data.hero_pwr)));

    const usize area_len = std::min<usize>(data.area_id.size(), 31u);
    std::memcpy(block.data() + 24u, data.area_id.data(), area_len);

    const usize item_count = std::min<usize>(data.inventory_items.size(), 64u);
    write_u32_le(block.data() + 56u, static_cast<u32>(item_count));
    for (usize i = 0; i < item_count; ++i) {
        const usize off = 64u + i * 8u;
        write_u32_le(block.data() + off, static_cast<u32>(data.inventory_items[i].first));
        write_u32_le(block.data() + off + 4u, static_cast<u32>(data.inventory_items[i].second));
    }

    block[kPs1McBlockBytes - 1u] = static_cast<byte>(xor_checksum(ByteSpan{block.data(), kPs1McBlockBytes - 1u}));
    return block;
}

Expected<Ps1MemoryCardImport, Str> import_ps1_memory_card_block(ByteSpan raw_block) {
    if (raw_block.size() != kPs1McBlockBytes) {
        return std::unexpected(Str("invalid PS1 memory-card block size (expected 8192 bytes)"));
    }
    if (std::memcmp(raw_block.data(), kPs1McMagic.data(), kPs1McMagic.size()) != 0) {
        return std::unexpected(Str("invalid PS1 memory-card block magic"));
    }
    const u8 expected_ck = xor_checksum(ByteSpan{raw_block.data(), kPs1McBlockBytes - 1u});
    if (std::to_integer<u8>(raw_block[kPs1McBlockBytes - 1u]) != expected_ck) {
        return std::unexpected(Str("PS1 memory-card block checksum mismatch"));
    }

    Ps1MemoryCardImport out{};
    out.zenny = static_cast<i64>(read_u32_le(raw_block.data() + 8u));
    out.hero_level = read_u32_le(raw_block.data() + 12u);
    out.hero_hp = static_cast<i64>(read_u32_le(raw_block.data() + 16u));
    out.hero_pwr = static_cast<i64>(read_u32_le(raw_block.data() + 20u));

    const char* area_ptr = reinterpret_cast<const char*>(raw_block.data() + 24u);
    out.area_id = Str(area_ptr, strnlen(area_ptr, 31u));

    const u32 item_count = std::min<u32>(read_u32_le(raw_block.data() + 56u), 64u);
    out.inventory_items.reserve(item_count);
    for (u32 i = 0; i < item_count; ++i) {
        const usize off = 64u + static_cast<usize>(i) * 8u;
        const u64 proto_id = read_u32_le(raw_block.data() + off);
        const i64 qty = static_cast<i64>(read_u32_le(raw_block.data() + off + 4u));
        out.inventory_items.emplace_back(proto_id, qty);
    }
    return out;
}

} // namespace bof3::legacy
