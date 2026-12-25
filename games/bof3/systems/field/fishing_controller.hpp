#pragma once

// area030 3D Fishing minigame controller hydrated strictly from CatalogView
// (fish, rod, lure, manillo, fishing_spot). Covers rod/lure physics, depth/tension/bite/tech
// meter, species catalog, size records, Fisher Rank, and wired Manillo coin/barter shop.

#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <openbof/contract.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace bof3::minigames {

using ::core::u8;
using ::core::u32;
using ::core::u64;
using ::core::f32;
using ::core::usize;
using ::core::Span;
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

class FishingController {
public:
    static constexpr u32 kDefaultSeed = 0xA030'F154u;

    FishingController() = default;

    void Reset(u32 seed = kDefaultSeed);
    void HydrateFromCatalog(const bof3::core::CatalogView& catalog);

    bool EnterSpot(u32 spot_index);
    bool SelectTackle(u32 rod_id, u32 lure_id);
    bool Cast(f32 power_norm, f32 aim_deg = 0.0f);
    TechRating TriggerTech(u8 tech_level);
    bool ReelStep(f32 dt, bool fast_reel, bool release_slack, sim::EventBus* events = nullptr);
    void Step(const FishingInput& input, f32 dt, sim::EventBus* events = nullptr);

    // Wired Manillo shop: supports both retail fish-barter recipes and Coin exchange.
    void OpenManilloShop() noexcept { m_phase = FishingPhase::ManilloShop; }
    void CloseManilloShop() noexcept;
    void DismissCatchCard() noexcept;
    bool PurchaseManilloTrade(u32 trade_id, systems::Inventory* inventory, bool use_coins = false);
    void AddCoins(u32 coins) noexcept { m_coins += coins; }
    void GrantFish(u32 fish_id, u32 quantity) noexcept { m_fish_bag[fish_id] += quantity; }

    FishingRenderStats Render(overlays::PsxPrimEmitter& emitter, u64 atlas_texture_id = 0xA0300001ULL) const;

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
    void AdvanceFishAI(ActiveFishActor& fish, f32 dt, f32 lure_match);
    void CompleteCatch(sim::EventBus* events);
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

    ankerl::unordered_dense::map<u32, u32> m_record_cm{};
    ankerl::unordered_dense::map<u32, u32> m_fish_bag{};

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
    CatchRecord m_last_catch{};
};

} // namespace bof3::minigames
