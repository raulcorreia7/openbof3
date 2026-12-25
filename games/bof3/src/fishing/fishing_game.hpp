#pragma once

// Fishing minigame simulation loaded from GameContent::catalog (fish, rod, lure, manillo, fishing_spot).
// Strictly engine::client-free; emits FishHooked/FishCaught events and flat openbof::RenderServiceTable batches.

#include <bof3/audio_cues.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>
#include <openbof/contract.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace sim {
class RulePipelineRegistry;
}

namespace bof3::fishing {

using namespace core;

inline constexpr u32 kFirstLureId = 28u;
inline constexpr u32 kFirstRodId = 46u;
inline constexpr u32 kFirstFishId = 56u;
inline constexpr u32 kDefaultFishAvgCm = 20u;
inline constexpr u32 kDefaultFishMaxCm = 40u;
inline constexpr u32 kDefaultFishPoints = 10u;
inline constexpr u32 kDefaultRodRange = 10u;
inline constexpr u32 kDefaultRodStrength = 10u;
inline constexpr f32 kDefaultLureDepth = 0.25f;
inline constexpr f32 kDefaultViewportAspect = 16.0f / 9.0f;

enum class FishingState : u8 {
    SpotSelect = 0,
    TackleSelect,
    CastRadar,
    UnderwaterWait,
    HookedReel,
    CatchCard,
    ManilloShop,
};

enum class FishMood : u8 {
    Cruise = 0,
    Curious,
    Approach,
    Strike,
    Spooked,
};

struct FishSpecies {
    u32 id = kFirstFishId;
    u32 avg_cm = kDefaultFishAvgCm;
    u32 max_cm = kDefaultFishMaxCm;
    u32 points = kDefaultFishPoints;
    std::vector<u32> preferred_lures{};
};

struct RodSpec {
    u32 id = kFirstRodId;
    u32 range = kDefaultRodRange;
    u32 strength = kDefaultRodStrength;
};

struct LureSpec {
    u32 id = kFirstLureId;
    u32 family = 0u;
    u32 level = 1u;
};

struct ManilloIngredient {
    u32 fish_id = kFirstFishId;
    u32 quantity = 1u;
};

struct ManilloTrade {
    u32 id = 0u;
    u32 item_id = 0u;
    u32 category = 0u;
    std::vector<ManilloIngredient> cost{};
};

struct SpotFishEntry {
    u32 fish_id = kFirstFishId;
    u32 population = 1u;
};

struct FishingSpot {
    u32 index = 0u;
    std::vector<SpotFishEntry> stock{};
    std::vector<u32> trade_ids{};
};

struct ActiveFish {
    u32 fish_id = kFirstFishId;
    f32 x = 0.0f;
    f32 depth = 0.5f;
    f32 target_x = 0.0f;
    f32 interest = 0.0f;
    f32 stamina = 1.0f;
    f32 max_stamina = 1.0f;
    u32 size_cm = kDefaultFishAvgCm;
    FishMood mood = FishMood::Cruise;
};

struct FishingCatch {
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
    u8 tech = 0u; // 1..4 lure action rhythm
    bool open_shop = false;
    bool exit_requested = false;
};

struct FishingRenderBatch {
    std::vector<openbof::MeshVertex> vertices{};
    std::vector<u32> indices{};
    std::vector<openbof::MeshDraw> meshes{};
    std::vector<openbof::SpriteDraw> sprites{};

    void Clear() noexcept {
        vertices.clear();
        indices.clear();
        meshes.clear();
        sprites.clear();
    }
};

class FishingGame {
public:
    static constexpr u64 kDefaultSeed = 0xF154'2026'0001ULL;
    static constexpr u64 kWaterTextureId = 0xF154'0001ULL;
    static constexpr u64 kArcTextureId = 0xF154'0002ULL;
    static constexpr u64 kRodTextureId = 0xF154'0003ULL;
    static constexpr u64 kLureTextureId = 0xF154'0004ULL;
    static constexpr u64 kFishTextureId = 0xF154'0005ULL;
    static constexpr u64 kGaugeTextureId = 0xF154'0006ULL;

    FishingGame() = default;

    void Reset(u64 seed = kDefaultSeed);
    void LoadFromContent(const GameContent& content);
    void LoadFromCatalog(const sim::PrototypeDb& catalog);
    void SetRngMode(sim::RngMode mode) noexcept { m_rng.SetMode(mode); }

    bool EnterSpot(u32 spot_index);
    bool SelectTackle(u32 rod_id, u32 lure_id);
    bool BeginCast(f32 power_norm, f32 aim_deg = 0.0f);
    void TriggerTech(u8 tech);
    bool ReelStep(f32 dt, bool fast_reel, bool slack_release, sim::EventBus* events = nullptr,
                  AudioCueRing* cues = nullptr, const sim::RulePipelineRegistry* rules = nullptr);
    void OpenManilloShop() noexcept;
    void CloseManilloShop() noexcept;
    void DismissCatchCard() noexcept;
    bool ExchangeTrade(u32 trade_id, systems::Inventory* inventory = nullptr, AudioCueRing* cues = nullptr);

    void Step(const FishingInput& input, f32 dt, sim::EventBus* events = nullptr, AudioCueRing* cues = nullptr,
              const sim::RulePipelineRegistry* rules = nullptr);

    void BuildRender(FishingRenderBatch& out, f32 viewport_aspect = kDefaultViewportAspect) const;
    void SubmitRender(const openbof::HostServiceTable* services, FishingRenderBatch& scratch,
                      f32 viewport_aspect = kDefaultViewportAspect) const;

    [[nodiscard]] FishingState State() const noexcept { return m_state; }
    [[nodiscard]] u32 ActiveSpot() const noexcept { return m_active_spot; }
    [[nodiscard]] u32 SelectedRod() const noexcept { return m_selected_rod_id; }
    [[nodiscard]] u32 SelectedLure() const noexcept { return m_selected_lure_id; }
    [[nodiscard]] f32 CastPower() const noexcept { return m_cast_power; }
    [[nodiscard]] f32 CastDistance() const noexcept { return m_cast_distance; }
    [[nodiscard]] f32 LureDepth() const noexcept { return m_lure_depth; }
    [[nodiscard]] f32 LureX() const noexcept { return m_lure_x; }
    [[nodiscard]] f32 Tension() const noexcept { return m_tension; }
    [[nodiscard]] f32 HookedDistance() const noexcept { return m_hooked_distance; }
    [[nodiscard]] f32 HookedStamina() const noexcept { return m_hooked_stamina; }
    [[nodiscard]] u8 LastTech() const noexcept { return m_last_tech; }
    [[nodiscard]] u8 TechStreak() const noexcept { return m_tech_streak; }
    [[nodiscard]] u32 TotalPoints() const noexcept { return m_total_points; }
    [[nodiscard]] u32 FisherRank() const noexcept;
    [[nodiscard]] u32 SnapsCount() const noexcept { return m_snaps_count; }
    [[nodiscard]] u32 EscapesCount() const noexcept { return m_escapes_count; }
    [[nodiscard]] u32 TradesCompleted() const noexcept { return m_trades_completed; }
    [[nodiscard]] const FishingCatch& LastCatch() const noexcept { return m_last_catch; }
    [[nodiscard]] u32 RecordCm(u32 fish_id) const noexcept;
    [[nodiscard]] u32 BagCount(u32 fish_id) const noexcept;
    void GrantFish(u32 fish_id, u32 quantity) noexcept;

    [[nodiscard]] usize FishCount() const noexcept { return m_species.size(); }
    [[nodiscard]] usize RodCount() const noexcept { return m_rods.size(); }
    [[nodiscard]] usize LureCount() const noexcept { return m_lures.size(); }
    [[nodiscard]] usize TradeCount() const noexcept { return m_trades.size(); }
    [[nodiscard]] usize SpotCount() const noexcept { return m_spots.size(); }
    [[nodiscard]] Span<const ActiveFish> ActiveFishList() const noexcept { return m_active_fish; }
    [[nodiscard]] const ManilloTrade* FindTrade(u32 trade_id) const noexcept;
    [[nodiscard]] const FishingSpot* FindSpot(u32 spot_index) const noexcept;

private:
    void LoadSpecies(const sim::PrototypeDb& catalog);
    void LoadRods(const sim::PrototypeDb& catalog);
    void LoadLures(const sim::PrototypeDb& catalog);
    void LoadTrades(const sim::PrototypeDb& catalog);
    void LoadSpots(const sim::PrototypeDb& catalog);
    void SpawnSpotFish(u32 spot_index);
    void StepSpotSelect(const FishingInput& input);
    void StepTackleSelect(const FishingInput& input);
    void StepCastRadar(const FishingInput& input, f32 dt);
    void StepUnderwater(const FishingInput& input, f32 dt, sim::EventBus* events, AudioCueRing* cues);
    void StepHooked(const FishingInput& input, f32 dt, sim::EventBus* events, AudioCueRing* cues,
                    const sim::RulePipelineRegistry* rules);
    void StepCatchCard(const FishingInput& input);
    void StepManilloShop(const FishingInput& input, AudioCueRing* cues);
    void AdvanceFishAI(ActiveFish& fish, f32 dt, f32 lure_match, f32 tech_bonus);
    void CompleteCatch(sim::EventBus* events, AudioCueRing* cues);
    void FailCatch(bool snapped, AudioCueRing* cues);
    [[nodiscard]] f32 ComputeLureMatch(const FishSpecies& spec) const noexcept;
    [[nodiscard]] const FishSpecies* FindSpecies(u32 fish_id) const noexcept;
    [[nodiscard]] const RodSpec* FindRod(u32 rod_id) const noexcept;
    [[nodiscard]] const LureSpec* FindLure(u32 lure_id) const noexcept;
    static void AppendWaterMesh(FishingRenderBatch& out);
    void AppendCastArcMesh(FishingRenderBatch& out) const;
    void AppendSprites(FishingRenderBatch& out, f32 aspect) const;

    std::vector<FishSpecies> m_species{};
    std::vector<RodSpec> m_rods{};
    std::vector<LureSpec> m_lures{};
    std::vector<ManilloTrade> m_trades{};
    std::vector<FishingSpot> m_spots{};
    std::vector<ActiveFish> m_active_fish{};

    ankerl::unordered_dense::map<u32, u32> m_record_cm{};
    ankerl::unordered_dense::map<u32, u32> m_fish_bag{};

    sim::DeterministicRng m_rng{kDefaultSeed, sim::RngMode::Modern};
    FishingState m_state = FishingState::SpotSelect;
    u32 m_active_spot = 0u;
    u32 m_selected_rod_id = kFirstRodId;
    u32 m_selected_lure_id = kFirstLureId;
    usize m_shop_cursor = 0u;
    f32 m_cast_power = 0.5f;
    f32 m_cast_dir = 1.0f;
    f32 m_cast_aim_deg = 0.0f;
    f32 m_cast_distance = 0.0f;
    f32 m_lure_x = 0.0f;
    f32 m_lure_depth = kDefaultLureDepth;
    f32 m_tech_timer = 0.0f;
    f32 m_tech_rhythm_bonus = 0.0f;
    u8 m_last_tech = 0u;
    u8 m_tech_streak = 0u;
    u32 m_hooked_fish_id = 0u;
    u32 m_hooked_size_cm = 0u;
    f32 m_hooked_distance = 0.0f;
    f32 m_hooked_stamina = 1.0f;
    f32 m_tension = 0.0f;
    f32 m_slack_timer = 0.0f;
    u32 m_total_points = 0u;
    u32 m_snaps_count = 0u;
    u32 m_escapes_count = 0u;
    u32 m_trades_completed = 0u;
    FishingCatch m_last_catch{};
};

} // namespace bof3::fishing
