#pragma once

// Reactive character growth reading retail 99-level catalog tables with uncapped post-99 scaling.

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>

#include "masters.hpp"

#include <array>
#include <entt/entity/registry.hpp>

namespace bof3 {

inline constexpr i64 kVanillaMaxLevel = 99;
inline constexpr i64 kVanillaMaxHp = systems::kDefaultPoolRefMax;
inline constexpr i64 kVanillaMaxAp = systems::kDefaultPoolRefMax;
inline constexpr i64 kVanillaMaxStat = systems::kDefaultPoolRefMax;

struct ExperienceProgress {
    i64 total_exp = 0;
};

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
};

inline constexpr usize kUnlockedSkillsInlineCap = 8u;

struct LevelUpSummary {
    entt::entity member = entt::null;
    i64 previous_level = 1;
    i64 new_level = 1;
    i64 levels_gained = 0;
    core::SmallVector<u32, kUnlockedSkillsInlineCap> unlocked_skills{};
};

struct GrowthConfig {
    bool vanilla_caps = false;
    i32 dragon_trial = 0;
    f64 exp_scale = 1.0;
};

class CharacterGrowth {
public:
    explicit CharacterGrowth(const MasterRoster* masters = nullptr) noexcept : m_masters(masters) {}

    void BindMasters(const MasterRoster* masters) noexcept { m_masters = masters; }

    // Looks up level `level` (1..99) from catalog `"growth"` (`<char>_<level>`),
    // extrapolating smoothly beyond Lv99 when `vanilla_caps` is false.
    [[nodiscard]] static GrowthStep QueryStep(const sim::PrototypeDb& catalog, StrView char_slug, i64 level,
                                              bool vanilla_caps);

    // Cumulative EXP required to reach `level` (supports uncapped extrapolation beyond Lv99).
    [[nodiscard]] static i64 ExpRequiredForLevel(const sim::PrototypeDb& catalog, StrView char_slug, i64 level,
                                                 bool vanilla_caps);

    // Adds EXP, applies all earned level-ups, Master deltas/milestones, marks stats dirty,
    // resolves derived stats, and emits LevelGained per level earned.
    LevelUpSummary GrantExp(entt::registry& reg, const sim::PrototypeDb& catalog, entt::entity member,
                            StrView char_slug, i64 exp_gain, const GrowthConfig& config, sim::EventBus* bus = nullptr,
                            const sim::RulePipelineRegistry* rules = nullptr) const;

    // Directly applies one level-up using retail row or uncapped extrapolation.
    bool AdvanceOneLevel(entt::registry& reg, const sim::PrototypeDb& catalog, entt::entity member, StrView char_slug,
                         const GrowthConfig& config, LevelUpSummary& summary, sim::EventBus* bus = nullptr,
                         const sim::RulePipelineRegistry* rules = nullptr) const;

private:
    static GrowthStep ReadCatalogRow(const sim::PrototypeRecord& rec);
    static GrowthStep FallbackStep(i64 level) noexcept;
    static GrowthStep ExtrapolatePost99(const GrowthStep& row99, i64 level);
    static void ApplyStepStats(systems::BaseAttributes& base, const GrowthStep& step, bool vanilla_caps) noexcept;

    const MasterRoster* m_masters = nullptr;
};

} // namespace bof3
