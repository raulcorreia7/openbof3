#pragma once

// area030 3D Fishing minigame controller hydrated strictly from CatalogView
// (fish, rod, lure, manillo, fishing_spot). Covers rod/lure physics, depth/tension/bite/tech
// meter, species catalog, size records, Fisher Rank, and wired Manillo coin/barter shop.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <engine/sim/event_bus.hpp>

#include <sdk/contract.hpp>
#include <utility>
#include <vector>

namespace bof3::field {

using ::core::f32;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
inline constexpr u32 kFirstLureId = 28u;
inline constexpr u32 kFirstRodId = 46u;
inline constexpr u32 kFirstFishId = 56u;
inline constexpr u32 kManilloCoinItemId = 78u;

enum class FishingPhase : u8 {
    SpotSelect = 0,
    TackleSelect = 1,
    CastRadar = 2,
    UnderwaterWait = 3,
    HookedReel = 4,
    CatchCard = 5,
    ManilloShop = 6,
};

enum class FishMood : u8 {
    Cruise = 0,
    Curious = 1,
    Approach = 2,
    Strike = 3,
    Spooked = 4,
};

enum class TechRating : u8 {
    None = 0,
    Good = 1,
    Great = 2,
    Tech = 3,
};

struct FishSpeciesDef {
    u32 id = kFirstFishId;
    u32 avg_cm = 20u;
    u32 max_cm = 40u;
    u32 points = 10u;
    std::vector<u32> preferred_lures{};
};

struct RodDef {
    u32 id = kFirstRodId;
    u32 range = 10u;
    u32 strength = 10u;
};

struct LureDef {
    u32 id = kFirstLureId;
    u32 family = 0u;
    u32 level = 1u;
    f32 sink_rate = 0.25f;
};

struct ManilloCostEntry {
    u32 fish_id = kFirstFishId;
    u32 quantity = 1u;
};

struct ManilloTradeDef {
    u32 id = 0u;
    u32 item_id = 0u;
    u32 category = 0u;
    u32 coin_cost = 0u; // Optional coin cost for coin-mode Manillo purchases
    std::vector<ManilloCostEntry> fish_cost{};
};

struct FishingSpotDef {
    u32 index = 0u;
    std::vector<std::pair<u32, u32>> stock{}; // (fish_id, population)
    std::vector<u32> trade_ids{};
};

struct ActiveFishActor {
    u32 fish_id = kFirstFishId;
    f32 x = 0.0f;     // 0..1 normalized distance from shore
    f32 depth = 0.5f; // 0..1 normalized water depth
    f32 target_x = 0.5f;
    f32 interest = 0.0f;
    f32 stamina = 1.0f;
    f32 max_stamina = 1.0f;
    u32 size_cm = 20u;
    FishMood mood = FishMood::Cruise;
};

struct CatchRecord {
    u32 fish_id = 0u;
    u32 size_cm = 0u;
    u32 points = 0u;
    bool new_record = false;
    bool valid = false;
};

struct FishingInput {
    f32 axis_x = 0.0f;
    f32 axis_y = 0.0f;
    u32 pressed_mask = 0u;
    u32 held_mask = 0u;
    u8 tech_button = 0u; // 1..4 retail rhythm tech input
    bool open_manillo_shop = false;
};

struct FishingRenderStats {
    usize water_quads = 0u;
    usize arc_quads = 0u;
    usize sprites_emitted = 0u;
};

struct FishingPersistentState {
    std::vector<std::pair<u32, u32>> record_cm{};
    std::vector<std::pair<u32, u32>> fish_bag{};
    u32 total_points = 0u;
    u32 coins = 0u;
    u32 snaps = 0u;
    u32 escapes = 0u;
    u32 trades_completed = 0u;
    u32 selected_rod_id = kFirstRodId;
    u32 selected_lure_id = kFirstLureId;
};

class FishingController {
public:
    static constexpr u32 kDefaultSeed = 0xA030'F154u;

    FishingController() = default;

    void Reset(u32 seed = kDefaultSeed);
    void HydrateFromCatalog(const bof3::core::CatalogView& catalog);
    [[nodiscard]] FishingPersistentState ExportState() const;
    void ImportState(const FishingPersistentState& state);
    void SyncFromInventory(const party::Inventory& inventory);

    bool EnterSpot(u32 spot_index);
    bool SelectTackle(u32 rod_id, u32 lure_id);
    bool Cast(f32 power_norm, f32 aim_deg = 0.0f);
    TechRating TriggerTech(u8 tech_level);
    bool ReelStep(f32 dt, bool fast_reel, bool release_slack, sim::EventBus* events = nullptr,
                  party::Inventory* inventory = nullptr);
    void Step(const FishingInput& input, f32 dt, sim::EventBus* events = nullptr);
    void Step(const FishingInput& input, f32 dt, sim::EventBus* events, party::Inventory* inventory);

    // Wired Manillo shop: supports both retail fish-barter recipes and Coin exchange.
    void OpenManilloShop() noexcept { m_phase = FishingPhase::ManilloShop; }
    void CloseManilloShop() noexcept;
    void DismissCatchCard() noexcept;
    bool PurchaseManilloTrade(u32 trade_id, party::Inventory* inventory, bool use_coins = false);
    void AddCoins(u32 coins) noexcept { m_coins += coins; }
    void GrantFish(u32 fish_id, u32 quantity);
    [[nodiscard]] usize ManilloCursor() const noexcept { return m_manillo_cursor; }
    [[nodiscard]] bool ManilloCoinMode() const noexcept { return m_manillo_coin_mode; }
    [[nodiscard]] std::vector<u32> ActiveSpotTradeIds() const;

    FishingRenderStats Render(story::PsxPrimEmitter& emitter, u64 atlas_texture_id = 0xA0300001ULL) const;

    [[nodiscard]] FishingPhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] u32 ActiveSpot() const noexcept { return m_active_spot; }
    [[nodiscard]] u32 SelectedRodId() const noexcept { return m_selected_rod_id; }
    [[nodiscard]] u32 SelectedLureId() const noexcept { return m_selected_lure_id; }
    [[nodiscard]] f32 CastPower() const noexcept { return m_cast_power; }
    [[nodiscard]] f32 CastDistanceMeters() const noexcept { return m_cast_distance_m; }
    [[nodiscard]] f32 LureX() const noexcept { return m_lure_x; }
    [[nodiscard]] f32 LureDepth() const noexcept { return m_lure_depth; }
    [[nodiscard]] f32 Tension() const noexcept { return m_tension; }
    [[nodiscard]] f32 TechMeter() const noexcept { return m_tech_meter; }
    [[nodiscard]] u8 TechStreak() const noexcept { return m_tech_streak; }
    [[nodiscard]] f32 HookedDistanceMeters() const noexcept { return m_hooked_distance_m; }
    [[nodiscard]] f32 HookedStamina() const noexcept { return m_hooked_stamina; }
    [[nodiscard]] u32 TotalPoints() const noexcept { return m_total_points; }
    [[nodiscard]] u32 Coins() const noexcept { return m_coins; }
    [[nodiscard]] u32 FisherRank() const noexcept;
    [[nodiscard]] u32 SnapsCount() const noexcept { return m_snaps; }
    [[nodiscard]] u32 EscapesCount() const noexcept { return m_escapes; }
    [[nodiscard]] u32 TradesCompleted() const noexcept { return m_trades_completed; }
    [[nodiscard]] const CatchRecord& LastCatch() const noexcept { return m_last_catch; }
    [[nodiscard]] u32 RecordCm(u32 fish_id) const noexcept;
    [[nodiscard]] u32 BagCount(u32 fish_id) const noexcept;

    [[nodiscard]] usize SpeciesCount() const noexcept { return m_species.size(); }
    [[nodiscard]] usize RodCount() const noexcept { return m_rods.size(); }
    [[nodiscard]] usize LureCount() const noexcept { return m_lures.size(); }
    [[nodiscard]] usize TradeCount() const noexcept { return m_trades.size(); }
    [[nodiscard]] usize SpotCount() const noexcept { return m_spots.size(); }
    [[nodiscard]] Span<const ActiveFishActor> ActiveFish() const noexcept { return m_active_fish; }
    [[nodiscard]] const ManilloTradeDef* FindTrade(u32 trade_id) const noexcept;
    [[nodiscard]] const FishingSpotDef* FindSpot(u32 spot_index) const noexcept;

private:
    void SpawnFishForSpot(u32 spot_index);
    void StepUnderwater(const FishingInput& input, f32 dt, sim::EventBus* events);
    void StepManilloInput(const FishingInput& input, party::Inventory* inventory);
    void StepTackleSelectInput(const FishingInput& input);
    void AdvanceFishAI(ActiveFishActor& fish, f32 dt, f32 lure_match);
    void CompleteCatch(sim::EventBus* events, party::Inventory* inventory = nullptr);
    void FailCatch(bool snapped);
    [[nodiscard]] f32 ComputeLureMatch(const FishSpeciesDef& spec) const noexcept;
    [[nodiscard]] const FishSpeciesDef* FindSpecies(u32 fish_id) const noexcept;
    [[nodiscard]] const RodDef* FindRod(u32 rod_id) const noexcept;
    [[nodiscard]] const LureDef* FindLure(u32 lure_id) const noexcept;

    std::vector<FishSpeciesDef> m_species{};
    std::vector<RodDef> m_rods{};
    std::vector<LureDef> m_lures{};
    std::vector<ManilloTradeDef> m_trades{};
    std::vector<FishingSpotDef> m_spots{};
    std::vector<ActiveFishActor> m_active_fish{};

    std::vector<std::pair<u32, u32>> m_record_cm{};
    std::vector<std::pair<u32, u32>> m_fish_bag{};

    bof3::core::GameRand m_rng{kDefaultSeed};
    FishingPhase m_phase = FishingPhase::SpotSelect;
    u32 m_active_spot = 0u;
    u32 m_selected_rod_id = kFirstRodId;
    u32 m_selected_lure_id = kFirstLureId;
    f32 m_cast_power = 0.0f;
    f32 m_cast_dir = 1.0f;
    f32 m_cast_aim_deg = 0.0f;
    f32 m_cast_distance_m = 0.0f;
    f32 m_lure_x = 0.5f;
    f32 m_lure_depth = 0.25f;
    f32 m_tech_meter = 0.0f;
    f32 m_tech_timer = 0.0f;
    u8 m_last_tech = 0u;
    u8 m_tech_streak = 0u;
    f32 m_tension = 0.0f;
    f32 m_slack_timer = 0.0f;
    f32 m_hooked_distance_m = 0.0f;
    f32 m_hooked_stamina = 0.0f;
    usize m_hooked_index = 0u;
    bool m_has_hooked = false;
    u32 m_total_points = 0u;
    u32 m_coins = 0u;
    u32 m_snaps = 0u;
    u32 m_escapes = 0u;
    u32 m_trades_completed = 0u;
    usize m_manillo_cursor = 0u;
    bool m_manillo_coin_mode = false;
    CatchRecord m_last_catch{};
};

// Interactive retail Parch Shisu cooking minigame (AREA130 / shisu_screen.c).
enum class ShisuMenuFocus : u8 {
    Command = 0,
    Ingredients = 1,
    Finished = 2,
};

struct ShisuResult {
    bool completed = false;
    bool passed = false;
    u32 dish_score = 0u;
    u8 dish_rank = 0u;
    u8 mix_rounds = 0u;
};

class ShisuScene {
public:
    static constexpr usize kIngredientCount = 4u;
    static constexpr u8 kMaxMixRounds = 8u;
    static constexpr u8 kMaxSeasoningCount = 20u;
    static constexpr u32 kPassScoreThreshold = 51u;
    static constexpr std::array<u32, kIngredientCount> kRetailIngredientIds{{77u, 35u, 36u, 86u}};

    void Begin(const party::Inventory& inventory, u32 mackerel_best_cm = 40u, bool vanilla_caps = false) noexcept;
    void Close() noexcept { m_active = false; }

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] ShisuMenuFocus Focus() const noexcept { return m_focus; }
    [[nodiscard]] u8 CommandCursor() const noexcept { return m_command_cursor; }
    [[nodiscard]] u8 IngredientCursor() const noexcept { return m_ingredient_cursor; }
    [[nodiscard]] u8 MixRounds() const noexcept { return m_rounds; }
    [[nodiscard]] u32 ToppingSize() const noexcept { return m_topping_size; }
    [[nodiscard]] const std::array<u32, kIngredientCount>& HeldCounts() const noexcept { return m_held; }
    [[nodiscard]] const std::array<u8, kIngredientCount>& UsedCounts() const noexcept { return m_used; }
    [[nodiscard]] const ShisuResult& Result() const noexcept { return m_result; }
    [[nodiscard]] const ::core::Str& StatusText() const noexcept { return m_status; }

    [[nodiscard]] ShisuResult Tick(u32 repeated, u32 pressed, party::Inventory& inventory);
    void Render(story::PsxPrimEmitter& emitter) const;

    [[nodiscard]] static u32 ComputeToppingSize(u32 mackerel_best_cm) noexcept;
    [[nodiscard]] static u32 ScoreRetailDish(u32 topping_size, const std::array<u8, kIngredientCount>& used,
                                             u8 rounds) noexcept;
    [[nodiscard]] static u8 RankFromScore(u32 score) noexcept;

private:
    bool m_active = false;
    ShisuMenuFocus m_focus = ShisuMenuFocus::Command;
    u8 m_command_cursor = 0u; // 0 = Mix, 1 = Finish
    u8 m_ingredient_cursor = 0u;
    u8 m_rounds = 0u;
    u32 m_topping_size = 11u;
    u8 m_spin_frame = 0u;
    std::array<u32, kIngredientCount> m_held{};
    std::array<u8, kIngredientCount> m_used{};
    ShisuResult m_result{};
    ::core::Str m_status{};
};

} // namespace bof3::field
