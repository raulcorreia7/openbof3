#pragma once

// Typed, zero-limits C++23 prototype schema and canonical PrototypeCatalog.
// Stores append-only tombstoned monotonic u32 runtime IDs backed by
// core::rules::DataPipeline and sim::PrototypeRegistryMap with deterministic
// SHA-256 content digesting and non-destructive mod patch/remove/restore.

#include <engine/core/json/json.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <utility>
#include <vector>

namespace bof3::data {

using ::core::byte;
using ::core::ByteSpan;
using ::core::Expected;
using ::core::f64;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::SHA256Digest;
using ::core::Span;
using ::core::Str;
using ::core::StrID;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

// Canonical prototype category keys matching Luau data.raw.<category>.
inline constexpr StrView kCategoryItem = "item";
inline constexpr StrView kCategoryWeapon = "weapon";
inline constexpr StrView kCategoryArmor = "armor";
inline constexpr StrView kCategoryAccessory = "accessory";
inline constexpr StrView kCategoryAbility = "ability";
inline constexpr StrView kCategoryEnemy = "enemy";
inline constexpr StrView kCategoryFormation = "formation";
inline constexpr StrView kCategoryBoss = "boss";
inline constexpr StrView kCategoryShop = "shop";
inline constexpr StrView kCategoryMaster = "master";
inline constexpr StrView kCategoryDragonGene = "dragon_gene";
inline constexpr StrView kCategoryDragonSplice = "dragon_splice";
inline constexpr StrView kCategoryCharacter = "character";
inline constexpr StrView kCategoryArea = "area";
inline constexpr StrView kCategoryDialogue = "dialogue";
inline constexpr StrView kCategorySpriteComposition = "sprite_composition";

inline constexpr std::array<StrView, 16u> kAllPrototypeCategories{{
    kCategoryItem,
    kCategoryWeapon,
    kCategoryArmor,
    kCategoryAccessory,
    kCategoryAbility,
    kCategoryEnemy,
    kCategoryFormation,
    kCategoryBoss,
    kCategoryShop,
    kCategoryMaster,
    kCategoryDragonGene,
    kCategoryDragonSplice,
    kCategoryCharacter,
    kCategoryArea,
    kCategoryDialogue,
    kCategorySpriteComposition,
}};

struct LootEntry {
    u32 item_index = 0u;
    u32 category = 0u;
    u8 rate = 0u;
    u8 flags = 0u;
};

struct EnemyReactionSpec {
    u8 condition = 0u;
    u8 modifier = 0u;
    u8 mask = 0u;
    u8 value = 0u;
    u32 pattern = 0u;
    std::vector<u32> skills{};
};

struct ShopStockEntry {
    u32 category = 0u;
    u32 item_index = 0u;
};

struct MasterMilestone {
    u32 levels_required = 0u;
    u32 ability_index = 0u;
};

struct LevelGrowthRow {
    u32 level = 1u;
    i64 exp_step = 0;
    i64 cumulative_exp = 0;
    i64 hp = 0;
    i64 ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    std::vector<u32> learned_abilities{};
};

struct ItemPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    u32 category_code = 0u;
    Str name{};
    Str description{};
    i64 price = 0;
    u32 effect_id = 0u;
    u32 flags = 0u;
    bool active = true;
};

struct WeaponPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 price = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    u32 elements = 0u;
    u32 eligible_mask = 0u;
    u32 slot = 0u;
    u32 flags = 0u;
    u32 effect_id = 0u;
    bool active = true;
};

struct ArmorPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 price = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    u32 elements = 0u;
    u32 eligible_mask = 0u;
    u32 slot = 0u;
    u32 flags = 0u;
    u32 effect_id = 0u;
    bool active = true;
};

struct AccessoryPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 price = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    u32 elements = 0u;
    u32 eligible_mask = 0u;
    u32 slot = 0u;
    u32 flags = 0u;
    u32 effect_id = 0u;
    bool is_fishing_gear = false;
    bool active = true;
};

struct AbilityPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 ap_cost = 0;
    i64 power = 0;
    u32 elements = 0u;
    u32 type = 0u;
    u32 flags = 0u;
    u32 ability_flags = 0u;
    bool active = true;
};

struct EnemyPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str area_path{};
    Str name{};
    i64 level = 0;
    i64 hp = 0;
    i64 ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    i64 exp = 0;
    i64 zenny = 0;
    u32 action_flags = 0u;
    u32 decision_pattern = 0u;
    u32 special_id = 0u;
    bool is_boss = false;
    LootEntry drop{};
    LootEntry steal{};
    std::vector<u32> initial_skills{};
    std::vector<u32> skills{};
    std::vector<u8> resistances{};
    std::vector<EnemyReactionSpec> reactions{};
    bool active = true;
};

struct FormationPrototype {
    Str id{};
    u32 runtime_id = 0u;
    Str area_path{};
    u32 encounter_slot = 0u;
    u32 rate = 0u;
    std::vector<u32> enemy_slots{};
    bool active = true;
};

struct BossPrototype {
    Str id{};
    u32 runtime_id = 0u;
    Str enemy_id{};
    u32 retail_index = 0u;
    u32 special_id = 0u;
    Str area_path{};
    Str name{};
    i64 level = 0;
    i64 hp = 0;
    i64 ap = 0;
    i64 exp = 0;
    i64 zenny = 0;
    bool active = true;
};

struct ShopPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    std::vector<ShopStockEntry> stock{};
    bool active = true;
};

struct MasterPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 hp_mod = 0;
    i64 ap_mod = 0;
    i64 power_mod = 0;
    i64 defense_mod = 0;
    i64 agility_mod = 0;
    i64 intelligence_mod = 0;
    std::vector<MasterMilestone> milestones{};
    bool active = true;
};

struct DragonGenePrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    Str description{};
    i64 ap_cost = 0;
    std::vector<i8> affinities{};
    std::vector<u32> bonus_skills{};
    std::vector<std::pair<u32, u8>> resistance_overrides{};
    bool active = true;
};

struct DragonSplicePrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    bool is_basic = false;
    i64 hp_mult_tenths = 10;
    i64 power_mult_tenths = 10;
    i64 defense_mult_tenths = 10;
    i64 agility_mult_tenths = 10;
    i64 intelligence_mult_tenths = 10;
    std::vector<u8> resistances{};
    std::vector<u32> skills{};
    std::vector<Str> recipe_genes{};
    bool active = true;
};

struct CharacterCombatRates {
    u8 willpower = 0u;
    u8 surprise_chance = 0u;
    u8 reprisal_chance = 0u;
    u8 critical_chance = 0u;
    u8 evasion = 0u;
    u8 accuracy = 0u;
};

struct CharacterPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 retail_index = 0u;
    Str name{};
    i64 starting_level = 1;
    i64 starting_exp = 0;
    i64 hp = 0;
    i64 ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    std::vector<u32> starting_equipment{};
    std::vector<u8> resistances{};
    std::vector<u32> starting_skills{};
    std::vector<LevelGrowthRow> growth{};
    bool active = true;
    Opt<CharacterCombatRates> combat_rates{};
};

struct AreaPrototype {
    Str id{};
    u32 runtime_id = 0u;
    u32 area_index = 0u;
    Str emi_path{};
    u32 width = 0u;
    u32 height = 0u;
    u32 tile_count = 0u;
    u32 cell_count = 0u;
    u32 encounter_count = 0u;
    u32 enemy_count = 0u;
    u32 dialogue_count = 0u;
    bool active = true;
};

struct DialoguePrototype {
    Str id{};
    u32 runtime_id = 0u;
    Str area_path{};
    u32 message_slot = 0u;
    Str text{};
    std::vector<Str> choices{};
    bool active = true;
};

struct SpriteCompositionPrototype {
    Str id{};
    u32 runtime_id = 0u;
    i32 priority = 0;
    Str op{"attach"};
    bool suppress_parent = false;
    u8 suppress_sides = 0u;
    std::vector<u32> areas{};
    std::vector<u32> encounters{};
    std::vector<u32> poses{};
    u32 part_count = 0u;
    Str luau_callback{};
    bool active = true;
};

struct CatalogCounts {
    usize items = 0u;
    usize weapons = 0u;
    usize armors = 0u;
    usize accessories = 0u;
    usize abilities = 0u;
    usize enemies = 0u;
    usize formations = 0u;
    usize bosses = 0u;
    usize shops = 0u;
    usize masters = 0u;
    usize dragon_genes = 0u;
    usize dragon_splices = 0u;
    usize characters = 0u;
    usize areas = 0u;
    usize dialogues = 0u;
    usize sprite_compositions = 0u;

    [[nodiscard]] usize Total() const noexcept {
        return items + weapons + armors + accessories + abilities + enemies + formations + bosses + shops + masters +
               dragon_genes + dragon_splices + characters + areas + dialogues + sprite_compositions;
    }
};

// Append-only tombstoned typed prototype table with stable monotonic u32 runtime IDs.
template <class T> class PrototypeTable {
public:
    Expected<u32, Str> Upsert(T record) {
        if (record.id.empty()) return std::unexpected(Str{"prototype id must be non-empty"});
        const StrID key{record.id};
        if (const auto it = m_by_id.find(key); it != m_by_id.end()) {
            const u32 rid = it->second;
            record.runtime_id = rid;
            record.active = true;
            m_records[rid] = std::move(record);
            return rid;
        }
        const auto rid = static_cast<u32>(m_records.size());
        record.runtime_id = rid;
        record.active = true;
        m_records.push_back(std::move(record));
        m_by_id.emplace(key, rid);
        return rid;
    }

    bool Remove(StrView id) noexcept {
        const auto it = m_by_id.find(StrID{id});
        if (it == m_by_id.end() || !m_records[it->second].active) return false;
        m_records[it->second].active = false;
        return true;
    }

    bool Restore(StrView id) noexcept {
        const auto it = m_by_id.find(StrID{id});
        if (it == m_by_id.end() || m_records[it->second].active) return false;
        m_records[it->second].active = true;
        return true;
    }

    [[nodiscard]] const T* Find(StrView id) const noexcept {
        const auto it = m_by_id.find(StrID{id});
        if (it == m_by_id.end()) return nullptr;
        const T& rec = m_records[it->second];
        return rec.active ? &rec : nullptr;
    }

    [[nodiscard]] T* FindMutable(StrView id) noexcept {
        const auto it = m_by_id.find(StrID{id});
        if (it == m_by_id.end()) return nullptr;
        T& rec = m_records[it->second];
        return rec.active ? &rec : nullptr;
    }

    [[nodiscard]] const T* FindByRuntimeId(u32 runtime_id) const noexcept {
        if (runtime_id >= m_records.size()) return nullptr;
        const T& rec = m_records[runtime_id];
        return rec.active ? &rec : nullptr;
    }

    [[nodiscard]] Opt<u32> FindRuntimeId(StrView id) const noexcept {
        const auto it = m_by_id.find(StrID{id});
        return it != m_by_id.end() ? Opt<u32>{it->second} : std::nullopt;
    }

    [[nodiscard]] Span<const T> All() const noexcept { return m_records; }

    [[nodiscard]] usize ActiveCount() const noexcept {
        usize count = 0u;
        for (const T& rec : m_records) {
            if (rec.active) ++count;
        }
        return count;
    }

    void Clear() noexcept {
        m_records.clear();
        m_by_id.clear();
    }

private:
    std::vector<T> m_records{};
    ankerl::unordered_dense::map<StrID, u32> m_by_id{};
};

class PrototypeCatalog {
public:
    PrototypeCatalog() = default;

    void Clear() noexcept;

    [[nodiscard]] Expected<u32, Str> Extend(ItemPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(WeaponPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(ArmorPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(AccessoryPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(AbilityPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(EnemyPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(FormationPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(BossPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(ShopPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(MasterPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(DragonGenePrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(DragonSplicePrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(CharacterPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(AreaPrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(DialoguePrototype record);
    [[nodiscard]] Expected<u32, Str> Extend(SpriteCompositionPrototype record);

    [[nodiscard]] ::core::rules::PatchResult Patch(StrView category, StrView id,
                                                   const ::core::rules::PatchOperation& op,
                                                   const ::core::StringSet& loaded_mods = {}, Str* out_error = nullptr);
    bool Remove(StrView category, StrView id) noexcept;
    bool Restore(StrView category, StrView id) noexcept;

    void Freeze();
    void Unfreeze() noexcept;
    [[nodiscard]] bool Frozen() const noexcept { return m_pipeline.Stage() == ::core::rules::DataStage::Frozen; }

    // Populates sim::PrototypeDb (Luau data.raw.*) and syncs PrototypeRegistryMap.
    void ExportToPrototypeDb(sim::PrototypeDb& out_db, StrView writer = "disc_compiler") const;
    void SyncFromPrototypeDb(const sim::PrototypeDb& db, const sim::PrototypeDb* previous = nullptr);

    // Deterministic SHA-256 over all active categories and records.
    [[nodiscard]] SHA256Digest RecomputeDigest();
    [[nodiscard]] const SHA256Digest& Digest() const noexcept { return m_digest; }
    [[nodiscard]] StrView DigestHex() const noexcept { return m_digest_hex; }

    [[nodiscard]] CatalogCounts Counts() const noexcept;
    [[nodiscard]] bool Empty() const noexcept { return Counts().Total() == 0u; }

    [[nodiscard]] const ::core::rules::DataPipeline& Pipeline() const noexcept { return m_pipeline; }
    [[nodiscard]] const sim::PrototypeRegistryMap& RegistryMap() const noexcept { return m_registry; }

    [[nodiscard]] const PrototypeTable<ItemPrototype>& Items() const noexcept { return m_items; }
    [[nodiscard]] const PrototypeTable<WeaponPrototype>& Weapons() const noexcept { return m_weapons; }
    [[nodiscard]] const PrototypeTable<ArmorPrototype>& Armors() const noexcept { return m_armors; }
    [[nodiscard]] const PrototypeTable<AccessoryPrototype>& Accessories() const noexcept { return m_accessories; }
    [[nodiscard]] const PrototypeTable<AbilityPrototype>& Abilities() const noexcept { return m_abilities; }
    [[nodiscard]] const PrototypeTable<EnemyPrototype>& Enemies() const noexcept { return m_enemies; }
    [[nodiscard]] const PrototypeTable<FormationPrototype>& Formations() const noexcept { return m_formations; }
    [[nodiscard]] const PrototypeTable<BossPrototype>& Bosses() const noexcept { return m_bosses; }
    [[nodiscard]] const PrototypeTable<ShopPrototype>& Shops() const noexcept { return m_shops; }
    [[nodiscard]] const PrototypeTable<MasterPrototype>& Masters() const noexcept { return m_masters; }
    [[nodiscard]] const PrototypeTable<DragonGenePrototype>& DragonGenes() const noexcept { return m_dragon_genes; }
    [[nodiscard]] const PrototypeTable<DragonSplicePrototype>& DragonSplices() const noexcept {
        return m_dragon_splices;
    }
    [[nodiscard]] const PrototypeTable<CharacterPrototype>& Characters() const noexcept { return m_characters; }
    [[nodiscard]] const PrototypeTable<AreaPrototype>& Areas() const noexcept { return m_areas; }
    [[nodiscard]] const PrototypeTable<DialoguePrototype>& Dialogues() const noexcept { return m_dialogues; }
    [[nodiscard]] const PrototypeTable<SpriteCompositionPrototype>& SpriteCompositions() const noexcept {
        return m_sprite_compositions;
    }

private:
    void SyncTypedFromJson(StrView category, StrView id, const ::core::json::Value& val);
    void EnsureWritablePipelineStage() noexcept;

    PrototypeTable<ItemPrototype> m_items{};
    PrototypeTable<WeaponPrototype> m_weapons{};
    PrototypeTable<ArmorPrototype> m_armors{};
    PrototypeTable<AccessoryPrototype> m_accessories{};
    PrototypeTable<AbilityPrototype> m_abilities{};
    PrototypeTable<EnemyPrototype> m_enemies{};
    PrototypeTable<FormationPrototype> m_formations{};
    PrototypeTable<BossPrototype> m_bosses{};
    PrototypeTable<ShopPrototype> m_shops{};
    PrototypeTable<MasterPrototype> m_masters{};
    PrototypeTable<DragonGenePrototype> m_dragon_genes{};
    PrototypeTable<DragonSplicePrototype> m_dragon_splices{};
    PrototypeTable<CharacterPrototype> m_characters{};
    PrototypeTable<AreaPrototype> m_areas{};
    PrototypeTable<DialoguePrototype> m_dialogues{};
    PrototypeTable<SpriteCompositionPrototype> m_sprite_compositions{};

    ::core::rules::DataPipeline m_pipeline{};
    sim::PrototypeRegistryMap m_registry{};
    SHA256Digest m_digest{};
    Str m_digest_hex{};
};

} // namespace bof3::data
