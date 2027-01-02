#pragma once

// Pure headless C++23 deterministic Fairy Village simulation.
// Models fairy population, 60 authentic archetypes and aptitude stats, jobs,
// rooms/upgrades (Scholar, Merchant, Inn, Gift, Fortune, Explorer, Antiques,
// Music, Casino, Copy Shop), expeditions, food supply, milestones, and
// uncapped scaling under UnlockedModern. Driven by Plane 1 PrototypeCatalog.
// Zero GPU, audio device, filesystem, or decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace bof3::sim_minigames {

using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Span;
using ::core::Str;
using ::core::StrID;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr u32 kFairyArchetypeCount = 60u;
inline constexpr u32 kFairyClassicMaxPopulation = 20u;
inline constexpr u32 kFairyClassicMaxFood = 99u;
inline constexpr u32 kFairyClassicRoomCount = 8u;
inline constexpr u32 kFairyClassicMaxCulture = 7u;
inline constexpr u32 kFairyClassicMaxJobProgress = 10u;
inline constexpr u32 kFairyClassicMaxMerchantLevel = 11u;
inline constexpr u32 kFairyCultureThresholdCount = 7u;
inline constexpr u32 kFairyJobProgressCapCount = 13u;
inline constexpr u32 kFairyCopyClassCount = 8u;
inline constexpr u32 kFairyCopyOutcomeCount = 5u;
inline constexpr u32 kFairyMusicLevelCapCount = 8u;
inline constexpr u32 kFairyConstructionCount = 12u;
inline constexpr u32 kFairyGiftCount = 20u;
inline constexpr u32 kFairyExploreRewardCount = 48u;
inline constexpr u32 kFairyExploreTripCount = 3u;
inline constexpr u8 kFairyCopyBrokenItemId = 0x37u; // Rice Ball (ITEM_RICE_BALL)
inline constexpr u32 kItemFlagUnsellable = 1u << 3u;

enum class FairyJobCode : u8 {
    Idle = 0u,
    Room1 = 1u,
    Room2 = 2u,
    Room3 = 3u,
    Room4 = 4u,
    Room5 = 5u,
    Room6 = 6u,
    Room7 = 7u,
    Room8 = 8u,
    Hunt = 9u,
    Clear = 10u,
    Build = 11u,
};

enum class FairyRoomType : u8 {
    Empty = 0u,
    Scholar = 4u,
    Merchant = 5u,
    Inn = 6u,
    Gift = 7u,
    Fortune = 8u,
    Explorer = 9u,
    Antiques = 10u,
    Music = 11u,
    Casino = 12u,
    Copy = 13u,
};

struct FairyArchetype {
    std::array<char, 6u> name{};
    std::array<u8, 4u> stats{}; // [0] hunt/explore, [1] build/clear, [2] merchant, [3] scholar/copy
};

struct FairyGiftSpec {
    u16 battles_required = 0u;
    u8 item_index = 0u;
    u8 item_category = 0u;
};

struct FairyExploreRewardSpec {
    u8 item_index = 0u;
    u8 item_category = 0u;
};

struct FairyExploreRollSpec {
    u8 base_roll = 0u;
    std::array<u8, 3u> tier_weights{};
};

struct FairyCopyClassSpec {
    u16 max_price = 0u;
    u16 wait_battles = 0u;
    u16 base_chance = 0u;
};

struct FairyCopyOutcomeSpec {
    u16 message_id = 0u;
    u16 full_message_id = 0u;
    u8 grant_count = 0u;
};

struct FairyJobRecord {
    bool active = false;
    u8 job_type = 0u; // 0=Idle, 1..N=Room(1-based), 9=Hunt, 10=Clear, 11=Build (or 12+ for extra modern rooms)
    u8 record_state = 0u;
    u8 copy_slot_state = 0u;
    u32 progress_anchor = 0u;
    u32 archetype_index = 0u;
    Str name{};
    std::array<u8, 4u> stats{};
};

struct FairyRoomSlot {
    FairyRoomType type = FairyRoomType::Empty;
    u8 subtype = 0u; // Scholar: 0=job progress, 1=culture; Explorer: 0=near,1=mid,2=far; Merchant: shop focus
    u8 style = 0u;   // Merchant style factor
    u8 level = 0u;
    u32 timer_anchor = 0u;
};

struct FairyVillageUpdateNote {
    u8 type = 0u; // 0=merchant, 1=music, 2=explore, 3=copy, 4/5=new room, 6=job_progress, 7=culture
    u32 fairy_slot = 0u;
};

struct CasinoHighLowResult {
    bool valid = false;
    bool won = false;
    u8 streak = 0u;
    std::array<u8, 9u> cards{};
    u8 bonus_mask = 0u;
    i64 stake = 0;
    i64 payout = 0;
};

struct FairyVillageState {
    bool initialized = false;
    i64 food_stock = 0;
    u32 culture = 0u;
    u32 job_progress = 1u;
    u32 clear_power = 0u;
    u32 build_power = 0u;
    u32 area_stage = 0u; // 0..11 retail growth stages
    u32 last_battle_count = 0u;
    std::array<u32, 6u> group_timers{}; // [1]=join, [2]=loss, [3]=food, [4]=culture, [5]=job_progress
    std::array<std::array<u16, 3u>, 3u> fortune_messages{};

    std::vector<FairyJobRecord> fairies{};
    std::vector<FairyRoomSlot> rooms{};
    std::vector<FairyVillageUpdateNote> last_updates{};
    std::vector<u32> joined_log{};
    std::vector<u32> lost_log{};
    u32 inn_rest_count = 0u;
    u32 casino_games_played = 0u;
    i64 casino_net_zenny = 0;
};

enum class VillageActionKind : u8 {
    InitVillage = 0u,
    TickVillage = 1u,
    AssignJob = 2u,
    ConfigureRoom = 3u,
    ExpandVillage = 4u,
    ClaimGift = 5u,
    ClaimExploreReward = 6u,
    SubmitCopyJob = 7u,
    ClaimCopyResult = 8u,
    PlayCasinoHighLow = 9u,
    RestAtInn = 10u,
};

struct VillageAction {
    VillageActionKind kind = VillageActionKind::TickVillage;
    u32 battle_count = 0u;
    u32 fairy_slot = 0u;
    u32 room_index = 0u;
    u8 job_type = 0u;
    FairyRoomType room_type = FairyRoomType::Empty;
    u8 room_subtype = 0u;
    u8 room_style = 0u;
    u8 item_category = 0u;
    u8 item_index = 0u;
    bool bag_has_space = true;
    i64 casino_stake = 0;
    u8 casino_payout_set = 0u;
    std::vector<u8> casino_guesses{}; // 0 = High, 1 = Low
};

struct VillageActionValidation {
    bool allowed = false;
    Str reason{};
};

struct VillageActionResult {
    bool executed = false;
    bool reward_granted = false;
    u8 reward_category = 0u;
    u8 reward_item_index = 0u;
    u8 reward_count = 0u;
    u16 message_id = 0u;
    i64 inn_hp_percent = 0;
    i64 inn_ap_percent = 0;
    CasinoHighLowResult casino_result{};
    Str rejection_reason{};
};

// Authentic retail tables matching commu00/00 and commu02/08.
extern const std::array<FairyArchetype, kFairyArchetypeCount> kFairyArchetypes;
extern const std::array<u16, kFairyCultureThresholdCount> kFairyCultureThresholds;
extern const std::array<u8, kFairyJobProgressCapCount> kFairyJobProgressCaps;
extern const std::array<FairyCopyClassSpec, kFairyCopyClassCount> kFairyCopyClasses;
extern const std::array<FairyCopyOutcomeSpec, kFairyCopyOutcomeCount> kFairyCopyOutcomes;
extern const std::array<u8, kFairyMusicLevelCapCount> kFairyMusicLevelCaps;
extern const std::array<u8, kFairyConstructionCount> kFairyConstructionThresholds;
extern const std::array<u8, kFairyConstructionCount> kFairyAreaRoomLimits;
extern const std::array<u8, kFairyExploreTripCount> kFairyExploreSuccessRolls;
extern const std::array<FairyExploreRollSpec, kFairyExploreTripCount> kFairyExploreRewardRolls;
extern const std::array<FairyGiftSpec, kFairyGiftCount> kFairyGifts;
extern const std::array<FairyExploreRewardSpec, kFairyExploreRewardCount> kFairyExploreRewards;
extern const std::array<u8, kFairyExploreTripCount> kFairyFortuneLabelCaps;
extern const std::array<std::array<u16, 8u>, 2u> kCasinoHighLowMultipliers;

struct VillageEvent {
    StrID event_id{};
    u32 slot = 0u;
    i64 value = 0;
};

class FairyVillageSim {
public:
    FairyVillageSim(const data::PrototypeCatalog* catalog = nullptr,
                    sim_rules::RuleLimits limits = sim_rules::RuleLimits::Classic1to1(),
                    sim::RulePipelineRegistry* pipelines = nullptr, sim::EventBus* event_bus = nullptr);

    void SetLimits(sim_rules::RuleLimits limits) noexcept { m_limits = limits; }
    [[nodiscard]] const sim_rules::RuleLimits& Limits() const noexcept { return m_limits; }

    void Reset();
    void InitVillage(u32 battle_count, sim_rules::DeterministicRng& rng);
    void TickVillage(u32 battle_count, sim_rules::DeterministicRng& rng);
    void RollFortuneLabels(sim_rules::DeterministicRng& rng);
    void SumClearBuildPower() noexcept;

    [[nodiscard]] u32 ActiveFairyCount() const noexcept;
    [[nodiscard]] u32 MaxPopulation() const noexcept;
    [[nodiscard]] i64 MaxFoodStock() const noexcept;
    [[nodiscard]] static u32 RoomSlotToJobCode(u32 room_index) noexcept;
    [[nodiscard]] i32 JobCodeToRoomIndex(u8 job_type) const noexcept;
    [[nodiscard]] u32 QueryUnlockedMusicTracks(u32 room_index) const noexcept;
    [[nodiscard]] u32 QueryAntiqueStockCount(u32 room_index) const noexcept;

    [[nodiscard]] VillageActionValidation Query(const VillageAction& action) const;
    [[nodiscard]] VillageActionResult Execute(const VillageAction& action, sim_rules::DeterministicRng& rng);

    [[nodiscard]] const FairyVillageState& State() const noexcept { return m_state; }
    [[nodiscard]] FairyVillageState& MutableState() noexcept { return m_state; }

private:
    struct ItemPriceFlags {
        u32 price = 0u;
        u32 flags = 0u;
    };

    void UpdateFoodStock(u32 active_count, u32 battle_count);
    void RaiseScholarCulture(u32 battle_count);
    void RaiseScholarJobProgress(u32 battle_count);
    void RunPopulationUpkeep(u32 active_count, u32 battle_count, sim_rules::DeterministicRng& rng);
    void ResolveExploreTrips(u32 battle_count, sim_rules::DeterministicRng& rng);
    void ResolveCopyJobs(u32 battle_count, sim_rules::DeterministicRng& rng);
    void ProgressMerchantRooms(u32 battle_count);
    void ProgressMusicRooms(u32 battle_count);
    void JoinOneFairy(u32 battle_count, sim_rules::DeterministicRng& rng);
    void LoseOneFairy(sim_rules::DeterministicRng& rng);
    [[nodiscard]] ItemPriceFlags LookupItemPriceAndFlags(u8 category, u8 item_index) const noexcept;
    [[nodiscard]] CasinoHighLowResult RunCasinoHighLow(i64 stake, Span<const u8> guesses, u8 payout_set,
                                                       sim_rules::DeterministicRng& rng);
    void PublishVillageEvent(StrID event_id, u32 slot, i64 value) const;

    const data::PrototypeCatalog* m_catalog = nullptr;
    sim_rules::RuleLimits m_limits{};
    sim::RulePipelineRegistry* m_pipelines = nullptr;
    sim::EventBus* m_event_bus = nullptr;
    FairyVillageState m_state{};
};

} // namespace bof3::sim_minigames
