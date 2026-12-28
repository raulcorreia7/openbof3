#pragma once

// CatalogView-driven 7x99 character growth tables (ryu, nina, garr, teepo, rei, momo, peco)
// updating unified Character progression and base stats with zero baked-in WorldTier scaling
// (all optional caps/scaling flow through RulePipelines).

#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/progression.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace bof3::party {

using ::core::i32;
using ::core::i64;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kPlayableCharacterCount = 7u;
inline constexpr i64 kRetailMaxLevel = 99;
inline constexpr usize kUnlockedSkillsInlineCap = 8u;

inline constexpr std::array<StrView, kPlayableCharacterCount> kPlayableCharacterSlugs{{
    "ryu",
    "nina",
    "garr",
    "teepo",
    "rei",
    "momo",
    "peco",
}};

struct GrowthStep {
    i64 exp_threshold = 0;
    i64 step_exp = 0;
    i32 hp = 0;
    i32 ap = 0;
    i32 power = 0;
    i32 defense = 0;
    i32 agility = 0;
    i32 intelligence = 0;
    std::array<u32, 2> skills{};
    u8 skill_count = 0u;
    bool from_catalog = false;
};

struct LevelUpSummary {
    CharacterId member = kInvalidCharacterId;
    i64 previous_level = 1;
    i64 new_level = 1;
    i64 levels_gained = 0;
    ::core::SmallVector<u32, kUnlockedSkillsInlineCap> unlocked_skills{};
    MasterSpecialRewardKind unlocked_master_reward = MasterSpecialRewardKind::None;
};

class GrowthService {
public:
    explicit GrowthService(const MasterRoster* masters = nullptr) noexcept : m_masters(masters) {}

    void BindMasters(const MasterRoster* masters) noexcept { m_masters = masters; }

    // Queries level `level` from CatalogView `"growth"` (`<char_slug>_<level>`),
    // extrapolating smoothly beyond Lv99 unless capped by a RulePipeline.
    [[nodiscard]] static GrowthStep QueryStep(const core::CatalogView& catalog, StrView char_slug, i64 level);

    [[nodiscard]] static i64 ExpRequiredForLevel(const core::CatalogView& catalog, StrView char_slug, i64 level);

    // Grants EXP to `member`, writing atomically into unified Character::progression and Character::base,
    // applying Master deltas/skills/rewards, and consulting RulePipelines (`bof3.stat_clamp_level`,
    // `bof3.stat_clamp_hp`, `bof3.stat_clamp_pwr`, `character.stat`).
    LevelUpSummary GrantExp(Character& member, const core::CatalogView& catalog, StrView char_slug, i64 exp_gain,
                            sim::RulePipelineRegistry* rules = nullptr, ::core::FrameArena* arena = nullptr,
                            CharacterId member_id = kInvalidCharacterId) const;
    LevelUpSummary GrantExp(PartyRoster& roster, const core::CatalogView& catalog, CharacterId member,
                            StrView char_slug, i64 exp_gain, sim::RulePipelineRegistry* rules = nullptr,
                            ::core::FrameArena* arena = nullptr) const;

private:
    [[nodiscard]] static GrowthStep ReadCatalogRow(const sim::PrototypeRecord& rec);
    [[nodiscard]] static GrowthStep FallbackStep(i64 level) noexcept;
    [[nodiscard]] static GrowthStep ExtrapolatePost99(const GrowthStep& row99, i64 level);

    const MasterRoster* m_masters = nullptr;
};

} // namespace bof3::party
