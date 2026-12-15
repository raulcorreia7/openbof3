#pragma once

// Zero-limits Breath of Fire III playable slice components, RulePipelines, and free functions.
// Links ZERO sdk_content_retail and ZERO game_legacy.{dll,so,dylib}.
// Classic console caps (3 party, 999 stats, Lv 99, 6 gear slots, 99 stack, 9,999,999 zenny)
// live exclusively in opt-in games/bof3/packs/vanilla_caps/.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace bof3 {

using namespace engine::types;
using namespace engine::core::literals;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

inline constexpr StrId kPipeDamageFormula = "bof3.damage_formula"_id;
inline constexpr StrId kPipeShopPrice = "bof3.shop_price"_id;
inline constexpr StrId kPipeShopStock = "bof3.shop_stock"_id;
inline constexpr StrId kPipeTurnOrder = "bof3.turn_order"_id;

struct EquipmentSlot {
    StrId slot_id;
    u64 item_proto_id = 0;
};

// Uncapped character stats (int64_t stats, uint32_t level, dynamic equipment slots).
struct ActorStats {
    i64 hp = 100;
    i64 max_hp = 100;
    i64 ap = 20;
    i64 max_ap = 20;
    i64 pwr = 25;
    i64 def = 15;
    i64 agl = 18;
    i64 intel = 14;
    u32 level = 1;
    std::vector<EquipmentSlot> equipment;
};

// Uncapped party roster (std::vector of EnTT entities; zero 3-member hard cap).
struct Party {
    std::vector<entt::entity> members;
};

// Uncapped inventory (uint64_t proto IDs -> int64_t quantities, int64_t zenny).
struct Inventory {
    ankerl::unordered_dense::map<u64, i64> items;
    i64 zenny = 0;
};

struct ShopEntry {
    u64 proto_id = 0;
    i64 base_price = 0;
    i64 stock = 0;
};

struct ShopStock {
    StrId shop_id;
    std::vector<ShopEntry> entries;
};

struct FieldArea {
    Str area_id;
    u32 width = 16;
    u32 height = 16;
    Vec3 player_pos{2.0f, 1.0f, 2.0f};
    Opt<f32> camera_yaw{};
    Opt<f32> camera_distance{};
    Vec3 facing{0.0f, 0.0f, 1.0f};
};

struct BattleCombatant {
    entt::entity entity = entt::null;
    bool is_enemy = false;
    i64 hp = 100;
    i64 max_hp = 100;
    i64 pwr = 25;
    i64 def = 10;
    i64 agl = 15;
};

struct BattleState {
    std::vector<BattleCombatant> combatants;
    u32 turn_index = 0;
    bool active = false;
    bool victory = false;
};

struct DamageContext {
    i64 attacker_pwr = 0;
    i64 defender_def = 0;
    i64 damage = 0;
    bool critical = false;
};

enum class ShopRate : u8 { Standard, Coupons, Flier, Antiques };

struct ShopPriceContext {
    u64 proto_id = 0;
    i64 base_price = 0;
    i64 final_price = 0;
    bool is_sell = false;
    ShopRate rate = ShopRate::Standard;
};

struct ShopStockContext {
    StrId shop_id;
    std::vector<ShopEntry>* entries = nullptr;
};

struct TurnOrderContext {
    const std::vector<BattleCombatant>* combatants = nullptr;
    std::vector<usize>* order = nullptr;
};

struct SaveBlob {
    Str area_id;
    u32 area_width = 0;
    u32 area_height = 0;
    Vec3 player_pos{0.0f};
    i64 zenny = 0;
    std::vector<std::pair<u64, i64>> inventory_items;
    std::vector<ActorStats> party_stats;
    Str ecs_snapshot_json;
    ankerl::unordered_dense::map<Str, Str> mod_saves;
};

// Registers baseline game RulePipelines into SimWorld::rules().
void register_game_pipelines(engine::sim::SimWorld& world);

// Evaluates opt-in Luau cap rules (identity pass-through when vanilla_caps is not loaded).
[[nodiscard]] i64 evaluate_cap_rule(engine::sim::SimWorld& world, StrId rule_id, i64 value);
void apply_caps_to_actor(engine::sim::SimWorld& world, ActorStats& stats);
void apply_caps_to_party(engine::sim::SimWorld& world, Party& party);
void apply_caps_to_inventory(engine::sim::SimWorld& world, Inventory& inv);

// Shop transactions routed through ShopPricePipeline and cap rules.
[[nodiscard]] i64 shop_price(engine::sim::SimWorld& world, const ShopEntry& item, bool selling, ShopRate rate);
[[nodiscard]] bool shop_buy_item(engine::sim::SimWorld& world, Inventory& inv, ShopStock& shop, u64 proto_id, i64 qty,
                                 ShopRate rate = ShopRate::Standard);
[[nodiscard]] bool shop_sell_item(engine::sim::SimWorld& world, Inventory& inv, u64 proto_id, i64 qty, i64 base_price,
                                  ShopRate rate = ShopRate::Standard);

// Turn-based battle round routed through TurnOrderPipeline, DamageFormulaPipeline, and Luau damage hooks.
void resolve_battle_round(engine::sim::SimWorld& world, BattleState& battle);

// Synthetic save/load round-trip using entt::snapshot + SimWorld::mod_saves().
[[nodiscard]] SaveBlob save_slice_state(const engine::sim::SimWorld& world, const FieldArea& area, const Party& party,
                                        const Inventory& inv);
[[nodiscard]] bool load_slice_state(engine::sim::SimWorld& world, const SaveBlob& blob, FieldArea& out_area,
                                    Party& out_party, Inventory& out_inv);

} // namespace bof3
