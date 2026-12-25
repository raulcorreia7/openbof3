#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace bof3::save {

using ::core::byte;
using ::core::ByteSpan;
using ::core::Expected;
using ::core::i8;
using ::core::Opt;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr usize kRetailSaveBlockSize = 0x10B0u; // 4,272 bytes
inline constexpr usize kRetailSaveHeaderSize = 0x200u; // PS1 "SC" + title + CLUT + 3 icons
inline constexpr usize kRetailSaveFileSize = kRetailSaveHeaderSize + kRetailSaveBlockSize; // 0x12B0
inline constexpr usize kRetailSaveImageSize = 0x1E00u;
inline constexpr usize kRetailSaveChecksumOffset = 0x070u;
inline constexpr usize kRetailSaveFrameChecksumOffset = kRetailSaveHeaderSize + kRetailSaveChecksumOffset; // 0x270
inline constexpr usize kPs1MemCardBlockBytes = 8192u;
inline constexpr usize kObs2ExtensionOffset = 0x1E00u; // Lies cleanly past retail SAVE_IMAGE_SIZE
inline constexpr u32 kObs2Magic = 0x3253424Fu;         // "OBS2"
inline constexpr u32 kObs2Version = 1u;

#pragma pack(push, 1)

struct RetailGameClock {
    u8 hours = 0u;
    u8 minutes = 0u;
    u8 seconds = 0u;
    u8 thirtieths = 0u;
};

struct RetailDesertCrossing {
    u16 clock = 0u;
    u8 days = 0u;
    u8 reserve = 0u;
    bool operator==(const RetailDesertCrossing&) const noexcept = default;
};

struct RetailPartyOrders {
    u8 formation = 0u;
    u8 menu_flags = 0u;
    u8 order[2][3]{};
};

struct RetailFishingEquipment {
    u8 lure_id = 0u;
    u8 lure_count = 0u;
    u8 rod_id = 0u;
};

struct RetailReturnPoint {
    u32 x = 0u;
    u32 y = 0u;
    u16 area_id = 0u;
    u8 pending = 0u;
    u8 facing = 0u;
};

struct RetailStats {
    u16 max_hp = 0u;
    u16 max_ap = 0u;
    u16 power = 0u;
    u16 defense = 0u;
    u16 agility = 0u;
    u16 intelligence = 0u;
    u16 pad_0C = 0u;
    u8 willpower = 0u;
    u8 resistances[9]{};
    u8 surprise_chance = 0u;
    u8 reprisal_chance = 0u;
    u8 critical_chance = 0u;
    u8 evasion = 0u;
    u8 accuracy = 0u;
    u8 pad_1D[3]{};
};

struct RetailEquipment {
    u8 weapon = 0u;
    u8 shield = 0u;
    u8 helmet = 0u;
    u8 armor = 0u;
    u8 accessories[2]{};
};

struct RetailAbilitySet {
    u8 healing[10]{};
    u8 assist[10]{};
    u8 attack[10]{};
    u8 skill[10]{};
};

struct RetailCharacter {
    u8 name[5]{};
    u8 character_id = 0u;
    u8 level = 0u;
    u8 party_flags = 0u;
    u32 exp = 0u;
    u16 status = 0u;
    RetailEquipment equip{};
    u16 hp = 0u;
    u16 ap = 0u;
    u8 willpower = 0u;
    u8 inoculations = 0u;
    u8 fatigue = 0u;
    u8 master_id = 0u;
    RetailStats stats{};
    RetailStats base{};
    RetailAbilitySet abilities{};
    u8 master_level = 0u;
    i8 level_up_modifiers[6]{};
    u8 pad_8B[0x19]{};
};

struct RetailSaveSlotSummary {
    u8 name[5]{};
    u8 party_order[3]{};
    u8 level = 0u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    u8 pad_0B = 0u;
    RetailGameClock play_clock{};
    u32 exp = 0u;
    u8 event_flag = 0u;
    u8 pad_15[3]{};
    u8 pad_18[4]{};
};

struct RetailFairyJob {
    u8 active = 0u;
    u8 type = 0u;
    u16 record_state = 0u;
    u32 progress_anchor = 0u;
};

// Byte-exact 0x10B0 (4,272-byte) PS1 SaveData matching decomp/include/menu/save_data.h.
struct RetailSaveData {
    u8 scene_state[0x10]{};
    u8 unk_10[2]{};
    u8 scene_step = 0u;
    u8 scene_event[3]{};
    u16 scene_event_timer = 0u;
    u8 unk_18[2]{};
    u8 casino_payout_set = 0u;
    u8 pad_1B[5]{};
    u8 script_vars[4]{};
    u16 area_id = 0u;
    u8 pad_26 = 0u;
    u8 entry_facing = 0u;
    u32 entry_x = 0u;
    u32 entry_y = 0u;
    u8 stashed_party_ids[3]{};
    u8 stashed_battle_ids[3]{};
    u8 stashed_part_stock_tail[2]{};
    u8 pad_38[0x38]{};
    u16 checksum = 0u;
    u8 pad_72[6]{};
    i8 message_speed = 0;
    u8 snd_mono = 0u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    u8 bgm_muted = 0u;
    u8 battle_panel_off = 0u;
    u8 auto_run = 0u;
    u8 unk_7F[0x11]{};
    RetailCharacter characters[8]{};
    u8 scene_flag_rows[20][8]{};
    u8 scene_event_flags[40]{};
    u32 zenny = 0u;
    RetailDesertCrossing desert{};
    RetailPartyOrders party{};
    u32 encountered_enemies[8]{};
    u32 learned_abilities[8]{};
    u32 identified_enemies[8]{};
    RetailGameClock play_clock{};
    u8 search_spot_flags[0x20]{};
    u8 fish_best_catch[32]{};
    u8 chest_flags[0x20]{};
    u8 emi_loaded_character_index = 0u;
    u8 game_flags = 0u;
    RetailFishingEquipment fishing_equipment{};
    u8 snd_bgm_id = 0u;
    u8 pad_752[2]{};
    u32 battle_count = 0u;
    u32 total_zenny_earned = 0u;
    u32 chests_opened = 0u;
    u32 search_spots_found = 0u;
    u32 fishing_sessions = 0u;
    RetailReturnPoint return_point{};
    u8 inventory_ids[4][128]{};
    u8 inventory_counts[4][128]{};
    u8 vital_item_ids[32]{};
    u8 ability_stock[128]{};
    u8 fishing_rank = 0u;
    u8 pad_C15[5]{};
    u8 world_banner_state = 0u;
    u8 master_battle_streak = 0u;
    u8 battle_ability_cursors[3][3]{};
    u8 battle_item_category = 0u;
    u8 battle_item_page = 0u;
    u8 battle_item_cursor = 0u;
    u8 battle_target_rows[6][4]{};
    u8 gene_combos[0x30]{};
    u32 found_genes = 0u;
    u8 masters_met[3]{};
    u8 masters_apprenticed[3]{};
    u8 pad_C7A[2]{};
    RetailGameClock celerity_timer{};
    RetailGameClock bonebreak_timer{};
    u8 pad_C84[0x1C]{};
    RetailSaveSlotSummary summary{};
    u16 input_masks[9]{};
    u8 pad_CCE[2]{};
    u32 fairy_group_timers[6]{};
    u16 fairy_visited_area_id = 0u;
    i8 fairy_count = 0;
    u8 fairy_job_progress = 0u;
    u8 fairy_culture = 0u;
    u8 fairy_job_sum = 0u;
    u8 fairy_job_target = 0u;
    u8 fairy_return_armed = 0u;
    RetailFairyJob fairy_jobs[60]{};
    u8 fairy_rooms[16][4]{};
    u8 fairy_saved_names[60][5]{};
    u8 pad_103C[0x74]{};
};

// PS1 512-byte memory-card block header ("SC" + icon flags + Shift-JIS title + CLUT + 3x16x16 icons).
struct Ps1SaveFileHeader {
    u8 magic[2]{'S', 'C'};
    u8 icon_display_flag = 0x13u; // 3-frame animated icon
    u8 block_count = 1u;
    u8 title_sjis[64]{};
    u8 reserved[28]{};
    u8 icon_clut[32]{};
    u8 icon_frames[3][128]{};
};

#pragma pack(pop)

static_assert(sizeof(RetailGameClock) == 0x04u);
static_assert(sizeof(RetailDesertCrossing) == 0x04u);
static_assert(sizeof(RetailPartyOrders) == 0x08u);
static_assert(sizeof(RetailFishingEquipment) == 0x03u);
static_assert(sizeof(RetailReturnPoint) == 0x0Cu);
static_assert(sizeof(RetailStats) == 0x20u);
static_assert(sizeof(RetailEquipment) == 0x06u);
static_assert(sizeof(RetailAbilitySet) == 0x28u);
static_assert(sizeof(RetailCharacter) == 0xA4u);
static_assert(sizeof(RetailSaveSlotSummary) == 0x1Cu);
static_assert(sizeof(RetailFairyJob) == 0x08u);
static_assert(sizeof(Ps1SaveFileHeader) == kRetailSaveHeaderSize);
static_assert(sizeof(RetailSaveData) == kRetailSaveBlockSize);

static_assert(offsetof(RetailSaveData, scene_step) == 0x012u);
static_assert(offsetof(RetailSaveData, script_vars) == 0x020u);
static_assert(offsetof(RetailSaveData, area_id) == 0x024u);
static_assert(offsetof(RetailSaveData, entry_x) == 0x028u);
static_assert(offsetof(RetailSaveData, entry_y) == 0x02Cu);
static_assert(offsetof(RetailSaveData, checksum) == 0x070u);
static_assert(offsetof(RetailSaveData, message_speed) == 0x078u);
static_assert(offsetof(RetailSaveData, window_style) == 0x07Au);
static_assert(offsetof(RetailSaveData, characters) == 0x090u);
static_assert(offsetof(RetailSaveData, scene_flag_rows) == 0x5B0u);
static_assert(offsetof(RetailSaveData, scene_event_flags) == 0x650u);
static_assert(offsetof(RetailSaveData, zenny) == 0x678u);
static_assert(offsetof(RetailSaveData, desert) == 0x67Cu);
static_assert(offsetof(RetailSaveData, party) == 0x680u);
static_assert(offsetof(RetailSaveData, encountered_enemies) == 0x688u);
static_assert(offsetof(RetailSaveData, play_clock) == 0x6E8u);
static_assert(offsetof(RetailSaveData, fish_best_catch) == 0x70Cu);
static_assert(offsetof(RetailSaveData, chest_flags) == 0x72Cu);
static_assert(offsetof(RetailSaveData, battle_count) == 0x754u);
static_assert(offsetof(RetailSaveData, return_point) == 0x768u);
static_assert(offsetof(RetailSaveData, inventory_ids) == 0x774u);
static_assert(offsetof(RetailSaveData, inventory_counts) == 0x974u);
static_assert(offsetof(RetailSaveData, vital_item_ids) == 0xB74u);
static_assert(offsetof(RetailSaveData, ability_stock) == 0xB94u);
static_assert(offsetof(RetailSaveData, gene_combos) == 0xC40u);
static_assert(offsetof(RetailSaveData, found_genes) == 0xC70u);
static_assert(offsetof(RetailSaveData, celerity_timer) == 0xC7Cu);
static_assert(offsetof(RetailSaveData, bonebreak_timer) == 0xC80u);
static_assert(offsetof(RetailSaveData, summary) == 0xCA0u);
static_assert(offsetof(RetailSaveData, fairy_jobs) == 0xCF0u);
static_assert(offsetof(RetailSaveData, fairy_saved_names) == 0xF10u);

// Optional OBS2 modern extension stored in the tail of the 8192-byte PS1 block (0x1E00..0x1FFF).
// Retail bof3-classic ignores bytes past 0x12B0, preserving 100% bidirectional compatibility.
struct Obs2Extension {
    u32 version = kObs2Version;
    u32 flags = 0u;
    u64 active_mod_hash = 0u;
    u32 sideband_rng_seed = 0u;
    Str area_slug{};
    Str hero_full_name{};
    std::vector<Str> enabled_mods{};
};

enum class RetailSaveError : u8 {
    None = 0,
    InvalidSize,
    InvalidHeaderMagic,
    ChecksumMismatch,
    InvalidObs2Magic,
    Obs2ChecksumMismatch,
    Obs2TooLarge,
};

struct DecodedPs1SaveBlock {
    Ps1SaveFileHeader header{};
    RetailSaveData data{};
    Opt<Obs2Extension> obs2{};
};

// Castagnoli CRC-32C for OBS2 and WorldSnapshot integrity.
[[nodiscard]] u32 Crc32c(ByteSpan bytes) noexcept;

// Computes the exact retail PS1 16-bit additive checksum over SaveData (with checksum field zeroed).
[[nodiscard]] u16 ComputeRetailSaveChecksum(const RetailSaveData& data) noexcept;
[[nodiscard]] bool VerifyRetailSaveChecksum(const RetailSaveData& data) noexcept;

// Updates SaveData.summary from characters[0], party, play_clock, and options, then computes checksum.
void FinalizeRetailSaveData(RetailSaveData& data) noexcept;

// Builds a standard retail "SC" PS1 save block header with Shift-JIS title.
[[nodiscard]] Ps1SaveFileHeader BuildRetailSaveHeader(StrView ascii_title) noexcept;

// Encodes a RetailSaveData (+ optional OBS2 extension) into an 8192-byte PS1 memory-card block.
[[nodiscard]] Expected<std::array<byte, kPs1MemCardBlockBytes>, RetailSaveError>
EncodePs1SaveBlock(const RetailSaveData& data, StrView title = "BREATH OF FIRE III",
                   const Obs2Extension* obs2 = nullptr);

// Decodes and verifies an 8192-byte (or 0x12B0-byte) PS1 save block + optional OBS2 extension.
[[nodiscard]] Expected<DecodedPs1SaveBlock, RetailSaveError> DecodePs1SaveBlock(ByteSpan block_bytes);

} // namespace bof3::save
