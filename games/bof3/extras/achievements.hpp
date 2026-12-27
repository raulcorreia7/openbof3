#pragma once

// Opt-in BOF3 achievement definitions and lightweight trigger helpers backed by core::AchievementRegistry.

#include <engine/core/achievements.hpp>

namespace bof3::extras {

using ::core::i32;
using ::core::i64;
using ::core::StrID;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::usize;

namespace achievement_id {
inline constexpr ::core::StrView kFirstBattle = "bof3.first_battle";
inline constexpr ::core::StrView kFirstBoss = "bof3.first_boss";
inline constexpr ::core::StrView kDragonAwakened = "bof3.dragon_awakened";
inline constexpr ::core::StrView kMasterApprentice = "bof3.master_apprentice";
inline constexpr ::core::StrView kUnlimitedParty = "bof3.unlimited_party";
inline constexpr ::core::StrView kLevel100 = "bof3.level_100";
inline constexpr ::core::StrView kDragonTier5 = "bof3.dragon_tier_5";
inline constexpr ::core::StrView kDragonTier20 = "bof3.dragon_tier_20";
inline constexpr ::core::StrView kBigCatch = "bof3.big_catch";
inline constexpr ::core::StrView kFairyArchitect = "bof3.fairy_architect";
inline constexpr ::core::StrView kTreasureHunter = "bof3.treasure_hunter";
inline constexpr ::core::StrView kMyriaDefeated = "bof3.myria_defeated";
} // namespace achievement_id

void RegisterBof3Achievements(::core::AchievementRegistry& registry);

void OnBattleVictoryAchievements(::core::AchievementRegistry& registry, u16 encounter_id, bool is_boss, i32 dragon_tier,
                                 u64 tick);
void OnPartyStateAchievements(::core::AchievementRegistry& registry, usize active_party_count, i64 highest_level,
                              u64 tick);
void OnDragonTransformAchievement(::core::AchievementRegistry& registry, u64 tick);
void OnMasterApprenticeAchievement(::core::AchievementRegistry& registry, u64 tick);
void OnChestOpenedAchievement(::core::AchievementRegistry& registry, u64 tick);
void OnFishingCatchAchievement(::core::AchievementRegistry& registry, u64 tick);
void OnFairyBuildAchievement(::core::AchievementRegistry& registry, u64 tick);

} // namespace bof3::extras
