#pragma once

// Optional Breath of Fire III Retail Table Lowering Adapter (RW-09) & PS1 Memory-Card Importer.
// Lives strictly inside games/bof3/legacy/ (game_legacy.{dll,so,dylib}).
// games/bof3/libbof3_game.so links ZERO sdk_content_retail and ZERO game_legacy.{dll,so,dylib}.

#include <bof3/legacy/retail_adapter.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>

#include <vector>

namespace content::retail {
struct Enemy;
}

namespace bof3::legacy {

[[nodiscard]] Enemy decode_enemy(const content::retail::Enemy& enemy, ByteSpan battle);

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

struct Ps1MemoryCardImport {
    Str area_id;
    i64 zenny = 0;
    u32 hero_level = 1;
    i64 hero_hp = 100;
    i64 hero_pwr = 20;
    std::vector<std::pair<u64, i64>> inventory_items;
};

// Lower GAME, AREA, STATUS, AFLDKWA, SISYOU and BATTLE records from the supplied disc.
[[nodiscard]] Expected<RetailTableCounts, Str> lower_retail_tables_to_prototypes(const DiscCueReader& disc,
                                                                                 engine::sim::PrototypeDb& out_db);

// Encodes and parses synthetic PS1 8 KiB memory-card save blocks (header magic + XOR checksum).
[[nodiscard]] std::vector<byte> encode_synthetic_ps1_mc_block(const Ps1MemoryCardImport& data);
[[nodiscard]] Expected<Ps1MemoryCardImport, Str> import_ps1_memory_card_block(ByteSpan raw_block);

} // namespace bof3::legacy
