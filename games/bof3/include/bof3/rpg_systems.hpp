#pragma once

// Complete Slice 1 Refactored BOF3 RPG Core (RW-25..31, RW-33, RW-35).
// Zero legacy deps (ZERO sdk_content_retail, ZERO game_legacy.{dll,so,dylib}, ZERO SDL3).
// Zero console/retail caps in code (all caps live in opt-in vanilla_caps.luau).

#include <bof3/game_state.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace bof3 {

inline constexpr StrId kRelEquippedIn = "EquippedIn"_id;
inline constexpr StrId kRelApprenticeOf = "ApprenticeOf"_id;
inline constexpr StrId kPipeFormationBonus = "bof3.formation_bonus"_id;
inline constexpr StrId kPipeAbilityCost = "bof3.ability_cost"_id;
inline constexpr StrId kPipeGeneFusion = "bof3.gene_fusion"_id;
inline constexpr u32 kSemanticSaveSchemaVersion = 2u;

// --- RW-25: Party & Formations ---

enum class FormationKind : u8 {
    Default = 0,
    Attack,
    Defense,
    Chain,
    Refuge,
    Magic,
    Custom,
};

struct FormationBonus {
    f64 pwr_mult = 1.0;
    f64 def_mult = 1.0;
    f64 agl_mult = 1.0;
    f64 intel_mult = 1.0;
};

struct FormationContext {
    FormationKind kind = FormationKind::Default;
    StrId custom_formation_id;
    usize member_slot = 0;
    FormationBonus bonus{};
};

struct PartyRoster {
    std::vector<entt::entity> active;
    std::vector<entt::entity> reserve;
    FormationKind formation = FormationKind::Default;
};

void party_add_member(engine::sim::SimWorld& world, PartyRoster& roster, entt::entity member, bool to_active = true);
bool party_remove_member(PartyRoster& roster, entt::entity member);
bool party_swap_members(PartyRoster& roster, usize active_index, usize reserve_index);
bool party_reorder_active(PartyRoster& roster, usize index_a, usize index_b);
[[nodiscard]] FormationBonus compute_formation_bonus(engine::sim::SimWorld& world, FormationKind kind,
                                                     usize member_slot);
[[nodiscard]] f64 formation_target_weight(FormationKind kind, usize member_slot, usize party_size) noexcept;
[[nodiscard]] bool has_vital_item(const Inventory& inv, u64 vital_proto_id) noexcept;
[[nodiscard]] u32 party_flag_mask(const engine::sim::SimWorld& world, const PartyRoster& roster) noexcept;
[[nodiscard]] usize party_active_size(const PartyRoster& roster) noexcept;

// --- RW-26: XP Curve, Growth & Level-Up Progression ---

struct GrowthProfile {
    i64 hp_per_lv = 18;
    i64 ap_per_lv = 6;
    i64 pwr_per_lv = 5;
    i64 def_per_lv = 4;
    i64 agl_per_lv = 3;
    i64 intel_per_lv = 4;
    i64 base_xp_step = 100;
};

struct CharacterProgression {
    i64 exp = 0;
    bool poisoned = false;
    bool confused = false;
    bool blind = false;
    bool asleep = false;
    bool egg = false;
    bool berserk = false;
};

struct ExpProgress {
    i64 current_exp = 0;
    i64 level_start_exp = 0;
    i64 next_level_exp = 100;
    f32 ratio = 0.0f;
};

[[nodiscard]] i64 xp_required_for_level(u32 level, i64 base_xp_step = 100) noexcept;
[[nodiscard]] i64 character_xp_for_level(const engine::sim::SimWorld& world, entt::entity actor, u32 level,
                                         const engine::sim::PrototypeDb& prototypes);
[[nodiscard]] ExpProgress char_get_exp_progress(const engine::sim::SimWorld& world, entt::entity actor,
                                                const engine::sim::PrototypeDb* prototypes = nullptr);
void char_clear_status(CharacterProgression* prog, bool clear_all = true) noexcept;
void full_restore_actor(ActorStats& stats, CharacterProgression* prog = nullptr) noexcept;

// --- RW-27: Inventory & Dynamic RelationStore Equipment ---

enum class ItemCategory : u8 {
    Consumable = 0,
    Weapon,
    Armor,
    Accessory,
    KeyItem,
};

struct ItemDef {
    u64 proto_id = 0;
    Str id;
    ItemCategory category = ItemCategory::Consumable;
    i64 price = 0;
    i64 hp_bonus = 0;
    i64 pwr_bonus = 0;
    i64 def_bonus = 0;
    i64 agl_bonus = 0;
    i64 intel_bonus = 0;
    u32 eligible_actor_mask = 0xFFFFFFFFu;
};

struct ItemCatalog {
    ankerl::unordered_dense::map<u64, ItemDef> defs;

    void add(ItemDef def) {
        const u64 id = def.proto_id;
        defs.insert_or_assign(id, std::move(def));
    }

    [[nodiscard]] const ItemDef* find(u64 proto_id) const noexcept {
        const auto it = defs.find(proto_id);
        return it == defs.end() ? nullptr : &it->second;
    }
};

struct EquipStatDiff {
    i64 delta_hp = 0;
    i64 delta_pwr = 0;
    i64 delta_def = 0;
    i64 delta_agl = 0;
    i64 delta_intel = 0;
};

[[nodiscard]] bool equip_item(engine::sim::SimWorld& world, entt::entity actor, StrId slot_id, u64 item_proto_id,
                              Inventory& inv, const ItemCatalog& catalog, u32 actor_bit = 1u);
[[nodiscard]] bool unequip_item(engine::sim::SimWorld& world, entt::entity actor, StrId slot_id, Inventory& inv);
[[nodiscard]] EquipStatDiff preview_equip_stats(engine::sim::SimWorld& world, entt::entity actor, StrId slot_id,
                                                u64 candidate_proto_id, const ItemCatalog& catalog);
[[nodiscard]] ActorStats compute_effective_stats(engine::sim::SimWorld& world, entt::entity actor,
                                                 const ItemCatalog& catalog, FormationKind formation,
                                                 usize party_slot = 0);
void char_rebuild_stats(engine::sim::SimWorld& world, entt::entity actor, const ItemCatalog& catalog,
                        FormationKind formation, usize party_slot = 0);

// --- RW-28: Abilities & Magic Book ---

enum class ElementKind : u8 {
    None = 0,
    Fire,
    Ice,
    Thunder,
    Wind,
    Earth,
    Holy,
    Dark,
};

enum class AbilityUsability : u8 {
    FieldOnly = 0,
    BattleOnly,
    FieldAndBattle,
};

struct AbilityDef {
    u64 id = 0;
    Str name;
    i64 ap_cost = 0;
    ElementKind element = ElementKind::None;
    StrId custom_element_id;
    AbilityUsability usability = AbilityUsability::FieldAndBattle;
    i64 power = 0;
};

struct AbilityBook {
    std::vector<u64> learned_ids;
};

bool learn_ability(AbilityBook& book, u64 ability_id);
bool forget_ability(AbilityBook& book, u64 ability_id);
[[nodiscard]] bool has_ability(const AbilityBook& book, u64 ability_id) noexcept;
[[nodiscard]] i64 effective_ability_ap_cost(engine::sim::SimWorld& world, const AbilityDef& def);
[[nodiscard]] bool can_use_ability(engine::sim::SimWorld& world, const ActorStats& stats, const AbilityBook& book,
                                   const AbilityDef& def, bool in_battle);
[[nodiscard]] usize count_party_ability(const engine::sim::SimWorld& world, const PartyRoster& roster, u64 ability_id);

// --- RW-29: Masters Apprenticeship ---

struct MasterDef {
    Str id;
    i64 hp_mod = 0;
    i64 ap_mod = 0;
    i64 pwr_mod = 0;
    i64 def_mod = 0;
    i64 agl_mod = 0;
    i64 intel_mod = 0;
    std::vector<std::pair<u32, u64>> milestone_skills; // (levels_gained_required, ability_id)
};

struct MasterCatalog {
    ankerl::unordered_dense::map<Str, MasterDef> masters;

    void register_defaults();
    void register_master(MasterDef def);
    void sync_from_prototypes(const engine::sim::PrototypeDb& prototypes);
    [[nodiscard]] const MasterDef* find(StrView id) const noexcept;
};

struct Apprenticeship {
    Str master_id;
    u32 levels_gained = 0;
    std::vector<u64> claimed_skills;
};

void apprentice_to_master(engine::sim::SimWorld& world, entt::entity actor, entt::entity master_entity,
                          StrView master_id);

// Grants XP, advances 0..N levels applying Master growth modifiers & awarding milestone skills.
// Returns total levels gained.
u32 grant_experience(engine::sim::SimWorld& world, entt::entity actor, i64 xp_gain, const GrowthProfile& growth,
                     const MasterCatalog& masters, const engine::sim::PrototypeDb* prototypes = nullptr);

// --- RW-30: Skill Ink Bank (Skill Ink & Inoculation) ---

struct SkillInkBank {
    ankerl::unordered_dense::set<u64> stored_skills;
};

[[nodiscard]] bool record_skill_with_ink(const AbilityBook& book, SkillInkBank& bank, Inventory& inv, u64 skill_id,
                                         u64 skill_ink_proto_id);
[[nodiscard]] bool inoculate_skill(AbilityBook& target_book, const SkillInkBank& bank, u64 skill_id);

// --- RW-31: Dragon Genes & Fusion Matrix ---

struct DragonGeneBank {
    std::vector<Str> unlocked_genes;

    void unlock(StrView gene_id);
    [[nodiscard]] bool has(StrView gene_id) const noexcept;
};

struct DragonFormResult {
    Str form_id;
    f64 hp_mult = 1.0;
    f64 pwr_mult = 1.0;
    f64 def_mult = 1.0;
    f64 agl_mult = 1.0;
    std::vector<u64> granted_abilities;
    bool custom_mod_form = false;
    f64 intel_mult = 1.0;
    Str splice_id{};
    std::optional<std::array<u8, 9>> affinity_ranks{};
};

struct GeneFusionContext {
    Span<const StrView> genes;
    DragonFormResult result{};
};

[[nodiscard]] DragonFormResult fuse_dragon_genes(engine::sim::SimWorld& world,
                                                 const engine::sim::PrototypeDb* prototypes, Span<const StrView> genes,
                                                 StrView companion = {}, StrView second = {},
                                                 engine::core::Xoshiro256PlusPlus* rng = nullptr);

// --- RW-33: Shops & Inns ---

enum class ShopMode : u8 {
    BuyAndSell = 0,
    SellOnly,
};

[[nodiscard]] bool shop_buy_item_checked(engine::sim::SimWorld& world, Inventory& inv, ShopStock& shop, ShopMode mode,
                                         u64 proto_id, i64 qty);
[[nodiscard]] bool inn_rest(engine::sim::SimWorld& world, PartyRoster& roster, Inventory& inv, i64 price_per_member);
[[nodiscard]] bool inn_rest_for_total(engine::sim::SimWorld& world, PartyRoster& roster, Inventory& inv, i64 cost);

// --- RW-35: Versioned Uncapped SaveDiary ---

struct SaveDiary {
    u32 schema_version = kSemanticSaveSchemaVersion;
    u64 checksum = 0;
    SaveBlob slice{};
    FormationKind formation = FormationKind::Default;
    std::vector<u64> skill_notes;
    std::vector<Str> dragon_genes;
    std::vector<Apprenticeship> apprenticeships;
};

[[nodiscard]] u64 compute_save_diary_checksum(const SaveDiary& save) noexcept;
[[nodiscard]] SaveDiary capture_save_diary(const engine::sim::SimWorld& world, const FieldArea& area,
                                           const PartyRoster& roster, const Inventory& inv, const SkillInkBank& notes,
                                           const DragonGeneBank& genes);
[[nodiscard]] bool restore_save_diary(engine::sim::SimWorld& world, SaveDiary save, FieldArea& out_area,
                                      PartyRoster& out_roster, Inventory& out_inv, SkillInkBank& out_notes,
                                      DragonGeneBank& out_genes);

// Registers all Slice 1 RPG RulePipelines into SimWorld::rules().
void register_rpg_pipelines(engine::sim::SimWorld& world);

} // namespace bof3
