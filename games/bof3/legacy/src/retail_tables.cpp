#include <bof3/legacy/retail_tables.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/records.hpp>
#include <content/retail/resources.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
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

u32 word(ByteSpan bytes, usize offset) {
    return std::to_integer<u32>(bytes[offset]) | (std::to_integer<u32>(bytes[offset + 1]) << 8u);
}

// The five contiguous tables end at the first shop. Offsets are relative to the GAME entry payload.
std::vector<Item> parse_items(ByteSpan payload) {
    struct Table {
        usize start, stride;
    };
    static constexpr std::array<Table, 5> tables{{{0x33964 - 0x800, 18},
                                                  {0x340dc - 0x800, 24},
                                                  {0x348a4 - 0x800, 22},
                                                  {0x34e7c - 0x800, 20},
                                                  {0x33fdc - 0x800, 16}}};
    if (payload.size() < usa_shops.offset) throw std::runtime_error("truncated USA item tables");
    std::vector<Item> items;
    for (u32 category = 0; category < tables.size(); ++category) {
        const auto [start, stride] = tables[category];
        const usize count = usa_shops.category_sizes[category];
        if (start + stride * count > usa_shops.offset || catalog_name(payload.subspan(start, 12)) != "Nothing")
            throw std::runtime_error("bad item table placement");
        // Slot zero in each category denotes empty equipment or no item.
        for (u32 id = 1; id < count; ++id) {
            const auto row = payload.subspan(start + stride * id, stride);
            Item item{};
            item.name = catalog_name(row.first(12));
            item.id = id;
            item.category = category;
            item.price = static_cast<i32>(word(row, stride - 2));
            // The final two words in every GAME record are the FIRST.EMI help reference and price.
            const auto reference = word(row, stride - 4);
            if (reference < 0x4000u) throw std::runtime_error("invalid item help reference");
            item.effect = reference - 0x4000u;
            if (category >= std::to_underlying(ShopCategory::weapon) &&
                category <= std::to_underlying(ShopCategory::accessory)) {
                item.eligible = std::to_integer<u32>(row[12]);
                item.slot = std::to_integer<u32>(row[14]);
            }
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

std::vector<Ability> parse_spellbook(const DiscCueReader& disc, ByteSpan payload) {
    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto resources = content::retail::parse_resources(entry(first, content::retail::usa_addresses.resources));
    const auto table = content::retail::parse_abilities(payload);
    std::vector<Ability> abilities;
    abilities.reserve(table.rows.size());
    for (const auto& row : table.rows) {
        const auto id = static_cast<u32>(abilities.size());
        // The last word references the help text bank in FIRST.EMI. Slot zero is blank.
        const u32 reference = word(row.reserved, 0);
        if (reference < 0x4000u) throw std::runtime_error("invalid ability help reference");
        abilities.push_back(
            {catalog_name(row.name), id, row.cost, row.power, row.elements, row.type, row.flags, row.ability_flags,
             reference == 0x4000u ? Str{} : catalog_description(resources.second, reference - 0x4000u)});
    }
    return abilities;
}

void lower_abilities(const DiscCueReader& disc, ByteSpan payload, PrototypeDb& db, RetailTableCounts& counts) {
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

Loot enemy_loot(content::retail::EnemyItem item) {
    const auto& sizes = usa_shops.category_sizes;
    if (item.category >= sizes.size() || item.index >= sizes[item.category] || item.rate > 7)
        throw std::runtime_error("invalid enemy item");
    return {item.index, item.category, item.rate, item.flags};
}

void lower_enemy(const Enemy& unit, const Str& path, PrototypeDb& db, RetailTableCounts& counts) {
    PrototypeRecord rec{};
    rec.category = "enemy";
    rec.id = "enemy_" + std::to_string(counts.enemies++);
    rec.strings["area"] = path;
    rec.strings["name"] = unit.name;
    rec.flags["boss"] = unit.boss;
    rec.numbers["special_id"] = unit.special_id;
    rec.numbers["action_flags"] = unit.action_flags;
    rec.numbers["pattern"] = unit.tactics.pattern;
    rec.numbers["reactions"] = static_cast<f64>(unit.reactions.size());
    rec.numbers["index"] = unit.id;
    rec.numbers["level"] = unit.level;
    rec.numbers["hp"] = unit.hp;
    rec.numbers["ap"] = unit.ap;
    rec.numbers["pwr"] = unit.pwr;
    rec.numbers["def"] = unit.def;
    rec.numbers["agl"] = unit.agl;
    rec.numbers["intellect"] = unit.intellect;
    rec.numbers["xp"] = unit.xp;
    rec.numbers["zenny"] = unit.money;
    rec.numbers["drop_item"] = unit.drop.id;
    rec.numbers["drop_category"] = unit.drop.category;
    rec.numbers["drop_rate"] = unit.drop.rate;
    rec.numbers["steal_item"] = unit.steal.id;
    rec.numbers["steal_category"] = unit.steal.category;
    rec.numbers["steal_rate"] = unit.steal.rate;
    for (usize i = 0; i < unit.skills.size(); ++i) {
        if (unit.skills[i] >= counts.abilities) throw std::runtime_error("unknown enemy skill");
        rec.numbers["skill_" + std::to_string(i)] = unit.skills[i];
    }
    for (usize i = 0; i < unit.resistances.size(); ++i)
        rec.numbers["resistance_" + std::to_string(i)] = unit.resistances[i];
    db.upsert(std::move(rec));
}

void lower_encounters(const DiscCueReader& disc, PrototypeDb& db, RetailTableCounts& counts) {
    const auto battle_archive = read_archive(disc, "bin/battle/battle.emi");
    const auto battle = entry(battle_archive, content::retail::usa_addresses.modules[0]);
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
            if (enemy.hp) lower_enemy(decode_enemy(enemy, battle), file.path, db, counts);
        }
    }
}

} // namespace

Enemy decode_enemy(const content::retail::Enemy& enemy, ByteSpan battle) {
    // The enemy decision routine selects a random two-bit pair from the pattern byte.
    const auto pattern = [&](u8 index) {
        constexpr usize table = 0x800b51f8 - content::retail::usa_addresses.modules[0];
        if (index >= 35 || table + index >= battle.size()) throw std::runtime_error("invalid enemy decision pattern");
        return std::to_integer<u32>(battle[table + index]);
    };
    Enemy unit{};
    unit.id = enemy.id;
    unit.sprite_id = unit.id;
    unit.name = catalog_name(std::as_bytes(std::span{enemy.name}));
    unit.hp = enemy.hp;
    unit.ap = enemy.ap;
    unit.level = enemy.level;
    unit.pwr = enemy.power;
    unit.def = enemy.defense;
    unit.agl = enemy.agility;
    unit.intellect = enemy.intellect;
    unit.xp = enemy.experience;
    unit.money = enemy.zenny;
    unit.drop = enemy_loot(enemy.drop);
    unit.steal = enemy_loot(enemy.steal);
    unit.resistances.assign_range(enemy.resistances);

    // Every USA scripted opponent has a nonzero index at +0x84 and 0xffff at +0x16.
    // Invulnerable event actors also use this layout but have no fight to resolve.
    unit.special_id = enemy.unknown_81[3];
    if (enemy.hp == std::numeric_limits<u16>::max()) return unit;
    unit.boss = unit.special_id != 0 && enemy.unknown_15[1] == 255 && enemy.unknown_15[2] == 255;

    unit.action_flags = enemy.target;
    unit.tactics.pattern = pattern(enemy.choice_ai);
    unit.tactics.skills.assign_range(enemy.initial_skills);
    // Keep repeated move slots as weights for combat and unique first-use order for the catalog.
    const auto add_skills = [&](const auto& ids) {
        for (u8 id : ids) {
            if (id != 0 && !std::ranges::contains(unit.skills, id)) unit.skills.push_back(id);
        }
    };
    add_skills(enemy.initial_skills);
    for (const auto& action : enemy.actions) {
        // Unused action slots contain stale skill bytes.
        if (action.condition == 99) continue;
        auto& rule = unit.reactions.emplace_back();
        rule.condition = action.condition;
        rule.modifier = action.parameters[0];
        rule.mask = action.parameters[1];
        rule.value = action.parameters[2];
        rule.pattern = pattern(action.parameters[3]);
        rule.skills.assign_range(action.skills);
        add_skills(action.skills);
    }
    return unit;
}

std::vector<Ability> load_abilities(const DiscCueReader& disc) {
    const auto game = read_archive(disc, "bin/etc/game.emi");
    return parse_spellbook(disc, entry(game, content::retail::usa_addresses.game));
}

std::vector<Item> load_items(const DiscCueReader& disc) {
    const auto game = read_archive(disc, "bin/etc/game.emi");
    auto result = parse_items(entry(game, content::retail::usa_addresses.game));
    describe_items(disc, result);
    return result;
}

extern "C" bool engine_load_abilities(const char* source, std::vector<Ability>* out, Str* error) {
    return load_catalog(source, out, error, load_abilities);
}

extern "C" bool engine_load_items(const char* source, std::vector<Item>* items, Str* error) {
    return load_catalog(source, items, error, load_items);
}

Expected<RetailTableCounts, Str> lower_retail_tables_to_prototypes(const DiscCueReader& disc, PrototypeDb& out_db) {
    RetailTableCounts counts{};
    try {
        const auto game = read_archive(disc, "bin/etc/game.emi");
        const auto payload = entry(game, content::retail::usa_addresses.game);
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
