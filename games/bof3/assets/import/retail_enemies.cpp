#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/records.hpp>

#include "retail_tables_internal.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::kUsaShops;
using sim::PrototypeDb;
using sim::PrototypeRecord;

constexpr u8 kMaxDropRate = 7u;
constexpr usize kEnemyPatternTableAddr = 0x800b51f8u;
constexpr u8 kEnemyPatternCount = 35u;
constexpr u8 kUnusedEnemyActionCondition = 99u;
constexpr u8 kBossMarkerByte = 255u;

constexpr usize kSpecialIdOffset = 3u;
constexpr usize kActionPatternOffset = 3u;

Loot EnemyLoot(bof3::assets::formats::EnemyItem item) {
    const auto& sizes = kUsaShops.category_sizes;
    if (item.category >= sizes.size() || item.index >= sizes[item.category] || item.rate > kMaxDropRate) {
        throw std::runtime_error("invalid enemy item");
    }
    return {item.index, item.category, item.rate, item.flags};
}

void LowerEnemy(const Enemy& unit, const Str& path, PrototypeDb& db, RetailTableCounts& counts) {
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
    for (usize i = 0; i < unit.resistances.size(); ++i) {
        rec.numbers["resistance_" + std::to_string(i)] = unit.resistances[i];
    }
    db.Upsert(std::move(rec));
}

} // namespace

void LowerEncounters(const CatalogSource& disc, PrototypeDb& db, RetailTableCounts& counts) {
    const auto battle_archive = ReadArchive(disc, "bin/battle/battle.emi");
    const auto battle = Entry(battle_archive, bof3::assets::formats::kUsaAddresses.modules[0]);
    for (const auto& file : disc.ListFiles(".emi")) {
        if (!file.path.contains("/area")) continue;
        const auto archive = ReadArchive(disc, file.path);
        const auto block =
            bof3::assets::formats::ParseEncounters(Entry(archive, bof3::assets::formats::kUsaAddresses.encounters));
        ++counts.emi_archives_scanned;
        for (const auto& encounter : block.encounters) {
            if (!encounter.rate) continue;
            PrototypeRecord rec{};
            rec.category = "encounter";
            rec.id = "enc_" + std::to_string(counts.encounters++);
            rec.numbers["rate"] = encounter.rate;
            rec.strings["area"] = file.path;
            db.Upsert(std::move(rec));
        }
        for (const auto& enemy : block.enemies) {
            if (enemy.hp) LowerEnemy(DecodeEnemy(enemy, battle), file.path, db, counts);
        }
    }
}

Enemy DecodeEnemy(const bof3::assets::formats::Enemy& enemy, ByteSpan battle) {
    // The enemy decision routine selects a random two-bit pair from the pattern byte.
    const auto pattern = [&](u8 index) {
        constexpr usize kTableOffset = kEnemyPatternTableAddr - bof3::assets::formats::kUsaAddresses.modules[0];
        if (index >= kEnemyPatternCount || kTableOffset + index >= battle.size()) {
            throw std::runtime_error("invalid enemy decision pattern");
        }
        return std::to_integer<u32>(battle[kTableOffset + index]);
    };
    Enemy unit{};
    unit.id = enemy.id;
    unit.sprite_id = unit.id;
    unit.name = CatalogName(std::as_bytes(std::span{enemy.name}));
    unit.hp = enemy.hp;
    unit.ap = enemy.ap;
    unit.level = enemy.level;
    unit.pwr = enemy.power;
    unit.def = enemy.defense;
    unit.agl = enemy.agility;
    unit.intellect = enemy.intellect;
    unit.xp = enemy.experience;
    unit.money = enemy.zenny;
    unit.drop = EnemyLoot(enemy.drop);
    unit.steal = EnemyLoot(enemy.steal);
    unit.resistances.assign(enemy.resistances.begin(), enemy.resistances.end());

    // Every USA scripted opponent has a nonzero index at +0x84 and 0xffff at +0x16.
    // Invulnerable event actors also use this layout but have no fight to resolve.
    unit.special_id = enemy.unknown_81[kSpecialIdOffset];
    if (enemy.hp == std::numeric_limits<u16>::max()) return unit;
    unit.boss =
        unit.special_id != 0 && enemy.unknown_15[1] == kBossMarkerByte && enemy.unknown_15[2] == kBossMarkerByte;

    unit.action_flags = enemy.target;
    unit.tactics.pattern = pattern(enemy.choice_ai);
    unit.tactics.skills.assign(enemy.initial_skills.begin(), enemy.initial_skills.end());
    // Keep repeated move slots as weights for combat and unique first-use order for the catalog.
    const auto add_skills = [&](const auto& ids) {
        for (u8 id : ids) {
            if (id != 0 && !std::ranges::contains(unit.skills, id)) unit.skills.push_back(id);
        }
    };
    add_skills(enemy.initial_skills);
    for (const auto& action : enemy.actions) {
        // Unused action slots contain stale skill bytes.
        if (action.condition == kUnusedEnemyActionCondition) continue;
        auto& rule = unit.reactions.emplace_back();
        rule.condition = action.condition;
        rule.modifier = action.parameters[0];
        rule.mask = action.parameters[1];
        rule.value = action.parameters[2];
        rule.pattern = pattern(action.parameters[kActionPatternOffset]);
        rule.skills.assign(action.skills.begin(), action.skills.end());
        add_skills(action.skills);
    }
    return unit;
}

} // namespace bof3::assets::import
