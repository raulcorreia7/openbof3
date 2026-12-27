#include <bof3/systems/core/bof3_achievements.hpp>

#include <array>

namespace bof3::core {
namespace {

constexpr u16 kMyriaBossId = 55u;
constexpr usize kUnlimitedPartyThreshold = 4u;
constexpr i64 kUnlockedLevelMilestone = 100;
constexpr i32 kDragonTierMidMilestone = 5;
constexpr i32 kDragonTierMaxMilestone = 20;
constexpr i64 kTreasureHunterTarget = 10;

} // namespace

void RegisterBof3Achievements(::core::AchievementRegistry& registry) {
    using ::core::AchievementDef;
    constexpr std::array<AchievementDef, 12u> kDefs{{
        {StrID(achievement_id::kFirstBattle), "First Victory", "Win your first battle.", 1, false},
        {StrID(achievement_id::kFirstBoss), "Boss Slayer", "Defeat a story boss.", 1, false},
        {StrID(achievement_id::kDragonAwakened), "Brood Awakened", "Transform into a dragon in battle.", 1, false},
        {StrID(achievement_id::kMasterApprentice), "Apprentice", "Apprentice under a Master.", 1, false},
        {StrID(achievement_id::kUnlimitedParty), "Full Fellowship", "Lead four or more active party members.", 1,
         false},
        {StrID(achievement_id::kLevel100), "Beyond the Limit", "Reach Level 100 or higher.", 1, false},
        {StrID(achievement_id::kDragonTier5), "Dragon Trial V", "Win a battle at Dragon Tier 5 or higher.", 1, false},
        {StrID(achievement_id::kDragonTier20), "Apex of the Brood", "Win a battle at Dragon Tier 20.", 1, false},
        {StrID(achievement_id::kBigCatch), "Master Angler", "Land a catch at a fishing spot.", 1, false},
        {StrID(achievement_id::kFairyArchitect), "Fairy Architect", "Develop the Fairy Village.", 1, false},
        {StrID(achievement_id::kTreasureHunter), "Treasure Hunter", "Open ten treasure chests.", kTreasureHunterTarget,
         false},
        {StrID(achievement_id::kMyriaDefeated), "Goddess Vanquished", "Defeat Myria in battle.", 1, true},
    }};
    for (const auto& def : kDefs) {
        (void)registry.Register(def);
    }
}

void OnBattleVictoryAchievements(::core::AchievementRegistry& registry, u16 encounter_id, bool is_boss, i32 dragon_tier,
                                 u64 tick) {
    (void)registry.Unlock(StrID(achievement_id::kFirstBattle), tick);
    if (is_boss) (void)registry.Unlock(StrID(achievement_id::kFirstBoss), tick);
    if (encounter_id == kMyriaBossId) (void)registry.Unlock(StrID(achievement_id::kMyriaDefeated), tick);
    if (dragon_tier >= kDragonTierMidMilestone) (void)registry.Unlock(StrID(achievement_id::kDragonTier5), tick);
    if (dragon_tier >= kDragonTierMaxMilestone) (void)registry.Unlock(StrID(achievement_id::kDragonTier20), tick);
}

void OnPartyStateAchievements(::core::AchievementRegistry& registry, usize active_party_count, i64 highest_level,
                              u64 tick) {
    if (active_party_count >= kUnlimitedPartyThreshold) {
        (void)registry.Unlock(StrID(achievement_id::kUnlimitedParty), tick);
    }
    if (highest_level >= kUnlockedLevelMilestone) {
        (void)registry.Unlock(StrID(achievement_id::kLevel100), tick);
    }
}

void OnDragonTransformAchievement(::core::AchievementRegistry& registry, u64 tick) {
    (void)registry.Unlock(StrID(achievement_id::kDragonAwakened), tick);
}

void OnMasterApprenticeAchievement(::core::AchievementRegistry& registry, u64 tick) {
    (void)registry.Unlock(StrID(achievement_id::kMasterApprentice), tick);
}

void OnChestOpenedAchievement(::core::AchievementRegistry& registry, u64 tick) {
    (void)registry.Increment(StrID(achievement_id::kTreasureHunter), 1, tick);
}

void OnFishingCatchAchievement(::core::AchievementRegistry& registry, u64 tick) {
    (void)registry.Unlock(StrID(achievement_id::kBigCatch), tick);
}

void OnFairyBuildAchievement(::core::AchievementRegistry& registry, u64 tick) {
    (void)registry.Unlock(StrID(achievement_id::kFairyArchitect), tick);
}

} // namespace bof3::core
