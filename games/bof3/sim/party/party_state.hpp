#pragma once

// Pure headless C++23 Party, Roster, Inventory, Equipment, Master, Dragon Gene,
// and Shop value state backed by Plane 1 PrototypeCatalog and bof3::sim_rules.
// Supports both Classic1to1 (exact PS1 parity) and 64-bit uncapped UnlockedModern.
// Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::sim_party {

using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kNoMaster = 0xFFu;
inline constexpr u32 kEmptyCharacterId = 0xFFu;
inline constexpr usize kRetailCharacterSlots = 8u;
inline constexpr usize kRetailCharIdMapSize = 12u;
inline constexpr usize kRetailInventorySlots = 128u;
inline constexpr usize kRetailVitalSlots = 32u;
inline constexpr usize kRetailAbilityGroupSlots = 10u;
inline constexpr usize kRetailAbilityStockSlots = 128u;
inline constexpr usize kRetailAccessorySlots = 2u;
inline constexpr usize kRetailMasterCount = 17u;
inline constexpr usize kRetailGeneComboBytes = 48u;
inline constexpr usize kRetailEventFlagBytes = 40u;
inline constexpr usize kRetailLearnedAbilityWords = 8u;
inline constexpr usize kRetailMasterFlagBytes = 3u;
inline constexpr usize kRetailCharStatBonusStride = 5u;
inline constexpr u8 kPartyFlagJoined = 1u << 0u;
inline constexpr u8 kPartyFlagLocked = 1u << 1u;
inline constexpr u8 kMaxFatigue = 9u;
inline constexpr u8 kMaxFormationIndex = 9u;
inline constexpr u32 kCampRestEventFlag = 119u;
inline constexpr u32 kLangLyreEventFlag = 0x6Cu;
inline constexpr u32 kSummaryEventFlag = 0x92u;
inline constexpr u32 kAccessoryCouponsId = 27u;
inline constexpr u32 kAccessoryCupidsLyreId = 22u;
inline constexpr u32 kVitalFlierId = 1u;
inline constexpr u32 kShopGenmelEquipmentId = 6u;
inline constexpr u32 kShopGenmelItemsId = 7u;
inline constexpr u32 kItemUnsellableFlag = 1u << 3u;

enum class ItemCategory : u8 {
    Item = 0u,
    Weapon = 1u,
    Armor = 2u,
    Accessory = 3u,
    Vital = 4u,
};

enum class EquipSlot : u8 {
    Weapon = 0u,
    Shield = 1u,
    Helmet = 2u,
    Armor = 3u,
    Accessory1 = 4u,
    Accessory2 = 5u,
};

enum class EquipPreviewTrend : u8 {
    Same = 0u,
    Lower = 2u,
    Higher = 3u,
};

struct PartyLimits {
    sim_rules::RuleLimits rules = sim_rules::RuleLimits::UnlockedModern();
    usize max_active_party = 0u;      // 0 = uncapped (> 3)
    i64 max_item_stack = 0;           // 0 = uncapped (> 99)
    usize max_inventory_slots = 0u;   // 0 = uncapped (> 128)
    usize max_vital_slots = 0u;       // 0 = uncapped (> 32)
    usize max_ability_per_group = 0u; // 0 = uncapped (> 10)
    usize max_ability_stock = 0u;     // 0 = uncapped (> 128)
    usize max_accessory_slots = 0u;   // 0 = uncapped (> 2)

    [[nodiscard]] constexpr bool IsClassic() const noexcept { return rules.IsClassic(); }

    [[nodiscard]] static constexpr PartyLimits Classic1to1() noexcept {
        return PartyLimits{
            .rules = sim_rules::RuleLimits::Classic1to1(),
            .max_active_party = 3u,
            .max_item_stack = 99,
            .max_inventory_slots = kRetailInventorySlots,
            .max_vital_slots = kRetailVitalSlots,
            .max_ability_per_group = kRetailAbilityGroupSlots,
            .max_ability_stock = kRetailAbilityStockSlots,
            .max_accessory_slots = kRetailAccessorySlots,
        };
    }

    [[nodiscard]] static constexpr PartyLimits UnlockedModern() noexcept {
        return PartyLimits{
            .rules = sim_rules::RuleLimits::UnlockedModern(),
        };
    }
};

struct CharacterStatsBlock {
    i64 max_hp = 1;
    i64 max_ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    i64 extra_stat = 0;
    u8 willpower = 0u;
    std::array<u8, sim_rules::kResistanceSlotCount> resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
    u8 surprise_chance = 0u;
    u8 reprisal_chance = 0u;
    u8 critical_chance = 0u;
    u8 evasion = 0u;
    u8 accuracy = 0u;

    [[nodiscard]] bool operator==(const CharacterStatsBlock&) const noexcept = default;
};

struct EquipmentLoadout {
    u32 weapon = 0u;
    u32 shield = 0u;
    u32 helmet = 0u;
    u32 armor = 0u;
    std::vector<u32> accessories{0u, 0u};

    [[nodiscard]] u32 GetSlot(u32 slot_index) const noexcept;
    void SetSlot(u32 slot_index, u32 item_id);
    [[nodiscard]] bool operator==(const EquipmentLoadout&) const noexcept = default;
};

struct CharacterAbilityLists {
    std::vector<u32> healing{};
    std::vector<u32> assist{};
    std::vector<u32> attack{};
    std::vector<u32> skill{};

    [[nodiscard]] bool operator==(const CharacterAbilityLists&) const noexcept = default;
};

struct CharacterRecord {
    u32 record_slot = 0u;
    u32 character_id = 0u;
    Str name{};
    i64 level = 1;
    i64 exp = 0;
    u16 status = 0u;
    u8 party_flags = 0u;
    i64 hp = 1;
    i64 ap = 0;
    u8 willpower = 0u;
    u8 inoculations = 0u;
    u8 fatigue = 0u;
    u32 master_id = kNoMaster;
    i64 master_enroll_level = 1;
    sim_rules::MasterGrowthModifiers master_mods{};
    EquipmentLoadout equip{};
    CharacterStatsBlock base_stats{};
    CharacterStatsBlock derived_stats{};
    CharacterAbilityLists abilities{};

    [[nodiscard]] bool operator==(const CharacterRecord&) const noexcept = default;
};

struct InventoryStack {
    u32 item_id = 0u;
    i64 count = 0;

    [[nodiscard]] bool operator==(const InventoryStack&) const noexcept = default;
};

struct InventoryBag {
    std::array<std::vector<InventoryStack>, 4u> categories{};
    std::vector<u32> vital_items{};
    std::vector<u32> ability_stock{};

    [[nodiscard]] bool operator==(const InventoryBag&) const noexcept = default;
};

struct EquipPreviewResult {
    std::array<i64, 4u> values{}; // power, defense, intelligence, agility
    std::array<EquipPreviewTrend, 4u> trends{};
};

struct PartySimulationState {
    PartyLimits limits = PartyLimits::UnlockedModern();
    std::vector<CharacterRecord> roster{};
    std::vector<u32> field_order{};
    std::vector<u32> battle_order{};
    u8 formation = 0u;
    u8 party_menu_flags = 0u;
    i64 zenny = 0;
    i64 total_zenny_earned = 0;
    InventoryBag inventory{};
    u64 unlocked_genes_mask = 0u;
    std::vector<u32> extra_unlocked_genes{};
    std::array<u8, kRetailGeneComboBytes> recorded_gene_combos{};
    std::array<u8, kRetailMasterFlagBytes> masters_met{};
    std::array<u8, kRetailMasterFlagBytes> masters_apprenticed{};
    u8 master_battle_streak = 0u;
    std::array<u32, kRetailLearnedAbilityWords> learned_abilities_bits{};
    std::vector<u32> extra_learned_abilities{};
    std::array<u8, kRetailEventFlagBytes> scene_event_flags{};
    std::array<u8, kRetailCharacterSlots * kRetailCharStatBonusStride> char_stat_bonuses{};
    u32 area_id = 0u;
    u32 entry_x_fixed = 0u;
    u32 entry_y_fixed = 0u;
    u8 entry_facing = 0u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    u8 emi_loaded_character_index = 0u;
    u8 game_flags = 0u;
    u16 play_hours = 0u;
    u8 play_minutes = 0u;
    u8 play_seconds = 0u;
    u8 play_frames = 0u;
    u32 battle_count = 0u;
    u32 chests_opened = 0u;
    u32 search_spots_found = 0u;
    u32 fishing_sessions = 0u;
    std::array<u8, 4u> script_vars{};

    PartySimulationState();
    explicit PartySimulationState(PartyLimits lim);

    [[nodiscard]] CharacterRecord* FindCharacterBySlot(u32 record_slot) noexcept;
    [[nodiscard]] const CharacterRecord* FindCharacterBySlot(u32 record_slot) const noexcept;
    [[nodiscard]] CharacterRecord* FindCharacterById(u32 character_id) noexcept;
    [[nodiscard]] const CharacterRecord* FindCharacterById(u32 character_id) const noexcept;
    [[nodiscard]] bool HasVitalItem(u32 item_id) const noexcept;
    [[nodiscard]] bool HasUnlockedGene(u32 gene_id) const noexcept;
    void MarkLearnedAbility(u32 ability_id);
    [[nodiscard]] bool HasLearnedAbility(u32 ability_id) const noexcept;
    [[nodiscard]] bool TestEventFlag(u32 bit_index) const noexcept;
    void SetEventFlag(u32 bit_index) noexcept;
    void ClearEventFlag(u32 bit_index) noexcept;
    [[nodiscard]] bool HasActivePartyAccessory(u32 accessory_id) const noexcept;
    [[nodiscard]] u32 ComputeActiveShopDiscountPercent(u32 shop_id) const noexcept;
};

// Maps stored retail character IDs (0..11) to character record slot (0..7); identity for custom IDs >= 12.
[[nodiscard]] u32 ResolveCharacterSlot(u32 character_id) noexcept;

// Resolves category and prototype item metadata cleanly from Plane 1 PrototypeCatalog.
[[nodiscard]] bool CanEquipItem(u32 character_slot, u32 equip_slot, ItemCategory category, u32 item_id,
                                const data::PrototypeCatalog* catalog, const PartyLimits& limits) noexcept;
[[nodiscard]] i64 CountInventoryItem(const InventoryBag& bag, ItemCategory category, u32 item_id) noexcept;
[[nodiscard]] i64 CountEquippedItem(const CharacterRecord& rec, ItemCategory category, u32 item_id) noexcept;
[[nodiscard]] i64 LookupItemBasePrice(ItemCategory category, u32 item_id,
                                      const data::PrototypeCatalog* catalog) noexcept;
[[nodiscard]] bool IsItemSellable(ItemCategory category, u32 item_id, const data::PrototypeCatalog* catalog) noexcept;
[[nodiscard]] bool IsFishingGear(ItemCategory category, u32 item_id, const data::PrototypeCatalog* catalog) noexcept;

// Rebuilds derived_stats from base_stats, equipment, master passive script, fatigue, inoculations, and slot bonuses.
void RebuildCharacterStats(CharacterRecord& rec, const data::PrototypeCatalog* catalog, const PartyLimits& limits,
                           Span<const u8> char_stat_bonuses = {});

// Read-only equipment preview matching Char_PreviewEquip without mutating state.
[[nodiscard]] EquipPreviewResult PreviewEquipStats(const PartySimulationState& state, u32 character_slot,
                                                   u32 equip_slot, u32 item_id, const data::PrototypeCatalog* catalog);

// Initializes a PartySimulationState roster from Plane 1 CharacterPrototypes.
void SeedRosterFromCatalog(PartySimulationState& state, const data::PrototypeCatalog& catalog);

} // namespace bof3::sim_party
