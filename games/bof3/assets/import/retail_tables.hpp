#pragma once

// Optional Breath of Fire III Retail Table Lowering Adapter (RW-09) & PS1 Memory-Card Importer.
// Lives strictly inside games/bof3/importer/ (bof3_importer.{dll,so,dylib}).
// games/bof3/game.so links zero bof3_retail and zero bof3_importer.{dll,so,dylib}.

#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>

#include <vector>

namespace bof3::assets::formats {
struct Enemy;
}

namespace bof3::assets::import {

[[nodiscard]] Enemy DecodeEnemy(const bof3::assets::formats::Enemy& enemy, ByteSpan battle);

struct RetailTableCounts {
    usize items = 0;
    usize equipment = 0;
    usize abilities = 0;
    usize enemies = 0;
    usize encounters = 0;
    usize shops = 0;
    usize masters = 0;
    usize dragon_genes = 0;
    usize fishing_catalog = 0;
    usize emi_archives_scanned = 0;
};

inline constexpr i64 kDefaultMcHeroHp = 100;
inline constexpr i64 kDefaultMcHeroPwr = 20;

struct Ps1MemoryCardImport {
    Str area_id;
    i64 zenny = 0;
    u32 hero_level = 1;
    i64 hero_hp = kDefaultMcHeroHp;
    i64 hero_pwr = kDefaultMcHeroPwr;
    std::vector<std::pair<u64, i64>> inventory_items;
};

// Lower GAME, AREA, STATUS, AFLDKWA, SISYOU and BATTLE records from the supplied disc.
[[nodiscard]] Expected<RetailTableCounts, Str> LowerRetailTablesToPrototypes(const DiscSource& disc,
                                                                             sim::PrototypeDb& out_db);

// Encodes and parses synthetic PS1 8 KiB memory-card save blocks (header magic + XOR checksum).
[[nodiscard]] std::vector<byte> EncodeSyntheticPs1McBlock(const Ps1MemoryCardImport& data);
[[nodiscard]] Expected<Ps1MemoryCardImport, Str> ImportPs1MemoryCardBlock(ByteSpan raw_block);

} // namespace bof3::assets::import
