#include "character_growth.hpp"

#include <bof3/systems/enemy_scaling.hpp>

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace bof3 {
namespace {

constexpr i64 kDefaultStepExp = 120;
constexpr i64 kDefaultPost99StepExp = 16000;
constexpr i64 kPost99LevelWindow = 40;
constexpr f64 kPost99StepGrowthRate = 0.04;
constexpr i32 kFallbackHp = 8;
constexpr i32 kFallbackAp = 2;
constexpr i32 kFallbackCore = 1;
constexpr i32 kMinPost99HpGain = 4;

[[nodiscard]] i64 ReadI64(const sim::PrototypeRecord& rec, StrView key, i64 fallback = 0) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end()) return fallback;
    return static_cast<i64>(std::llround(it->second));
}

[[nodiscard]] Str GrowthKey(StrView char_slug, i64 level) {
    return Str{char_slug} + "_" + std::to_string(level);
}

[[nodiscard]] i64 ClampCap(i64 value, i64 floor_val, i64 vanilla_cap, bool vanilla_caps) noexcept {
    const i64 clamped = std::max(floor_val, value);
    return vanilla_caps ? std::min(clamped, vanilla_cap) : clamped;
}

[[nodiscard]] i32 ScalePost99Stat(i32 base99, i64 over_levels, i32 minimum) noexcept {
    if (base99 <= 0) return minimum;
    const f64 ratio =
        1.0 - (0.35 * (static_cast<f64>(over_levels) / static_cast<f64>(over_levels + kPost99LevelWindow)));
    return std::max(minimum, static_cast<i32>(std::llround(static_cast<f64>(base99) * ratio)));
}

} // namespace

GrowthStep CharacterGrowth::ReadCatalogRow(const sim::PrototypeRecord& rec) {
    GrowthStep step{};
    step.exp_threshold = ReadI64(rec, "exp");
    step.step_exp = ReadI64(rec, "step");
    step.hp = static_cast<i32>(ReadI64(rec, "hp"));
    step.ap = static_cast<i32>(ReadI64(rec, "ap"));
    step.power = static_cast<i32>(ReadI64(rec, "pwr"));
    step.defense = static_cast<i32>(ReadI64(rec, "def"));
    step.agility = static_cast<i32>(ReadI64(rec, "agl"));
    step.intelligence = static_cast<i32>(ReadI64(rec, "intel"));
    for (u8 i = 0u; i < 2u; ++i) {
        const auto skill = static_cast<u32>(std::max<i64>(0, ReadI64(rec, "skill_" + std::to_string(i))));
        if (skill != 0u) step.skills[step.skill_count++] = skill;
    }
    return step;
}

GrowthStep CharacterGrowth::FallbackStep(i64 level) noexcept {
    const i64 clamped = std::max<i64>(1, level);
    GrowthStep step{};
    step.step_exp = kDefaultStepExp * clamped;
    step.exp_threshold = (kDefaultStepExp * clamped * (clamped + 1)) / 2;
    step.hp = kFallbackHp;
    step.ap = kFallbackAp;
    step.power = kFallbackCore;
    step.defense = kFallbackCore;
    step.agility = (clamped % 2 == 0) ? kFallbackCore : 0;
    step.intelligence = (clamped % 2 == 1) ? kFallbackCore : 0;
    return step;
}

GrowthStep CharacterGrowth::ExtrapolatePost99(const GrowthStep& row99, i64 level) {
    const i64 over = std::max<i64>(1, level - kVanillaMaxLevel);
    const i64 base_step = row99.step_exp > 0 ? row99.step_exp : kDefaultPost99StepExp;
    const f64 exp_mult = 1.0 + (kPost99StepGrowthRate * static_cast<f64>(over));
    const i64 step_exp = std::max<i64>(1, static_cast<i64>(std::llround(static_cast<f64>(base_step) * exp_mult)));

    GrowthStep out{};
    out.step_exp = step_exp;
    // Closed-form sum of arithmetic progression above row99.exp_threshold.
    const f64 avg_step =
        static_cast<f64>(base_step) * (1.0 + (0.5 * kPost99StepGrowthRate * static_cast<f64>(over + 1)));
    out.exp_threshold = row99.exp_threshold + static_cast<i64>(std::llround(avg_step * static_cast<f64>(over)));
    out.hp = ScalePost99Stat(row99.hp, over, kMinPost99HpGain);
    out.ap = ScalePost99Stat(row99.ap, over, 1);
    out.power = ScalePost99Stat(row99.power, over, 1);
    out.defense = ScalePost99Stat(row99.defense, over, 1);
    out.agility = ScalePost99Stat(row99.agility, over, (over % 2 == 0) ? 1 : 0);
    out.intelligence = ScalePost99Stat(row99.intelligence, over, (over % 2 == 1) ? 1 : 0);
    return out;
}

GrowthStep CharacterGrowth::QueryStep(const sim::PrototypeDb& catalog, StrView char_slug, i64 level,
                                      bool vanilla_caps) {
    const i64 target = std::max<i64>(1, vanilla_caps ? std::min(level, kVanillaMaxLevel) : level);
    if (target <= kVanillaMaxLevel) {
        if (const auto* rec = catalog.find("growth", GrowthKey(char_slug, target))) {
            return ReadCatalogRow(*rec);
        }
        return FallbackStep(target);
    }

    GrowthStep anchor = FallbackStep(kVanillaMaxLevel);
    if (const auto* rec99 = catalog.find("growth", GrowthKey(char_slug, kVanillaMaxLevel))) {
        anchor = ReadCatalogRow(*rec99);
    } else if (const auto* rec98 = catalog.find("growth", GrowthKey(char_slug, kVanillaMaxLevel - 1))) {
        anchor = ReadCatalogRow(*rec98);
    }
    // Some retail rows (e.g. Peco Lv99) have step=0; recover step from Lv98 if present.
    if (anchor.step_exp <= 0) {
        if (const auto* rec98 = catalog.find("growth", GrowthKey(char_slug, kVanillaMaxLevel - 1))) {
            const GrowthStep row98 = ReadCatalogRow(*rec98);
            if (row98.step_exp > 0) anchor.step_exp = row98.step_exp;
        }
    }
    return ExtrapolatePost99(anchor, target);
}

i64 CharacterGrowth::ExpRequiredForLevel(const sim::PrototypeDb& catalog, StrView char_slug, i64 level,
                                         bool vanilla_caps) {
    if (level <= 1) return 0;
    return QueryStep(catalog, char_slug, level, vanilla_caps).exp_threshold;
}

void CharacterGrowth::ApplyStepStats(systems::BaseAttributes& base, const GrowthStep& step,
                                     bool vanilla_caps) noexcept {
    base.max_hp = ClampCap(base.max_hp + step.hp, 1, kVanillaMaxHp, vanilla_caps);
    base.max_ap = ClampCap(base.max_ap + step.ap, 0, kVanillaMaxAp, vanilla_caps);
    base.power = ClampCap(base.power + step.power, 1, kVanillaMaxStat, vanilla_caps);
    base.defense = ClampCap(base.defense + step.defense, 1, kVanillaMaxStat, vanilla_caps);
    base.agility = ClampCap(base.agility + step.agility, 1, kVanillaMaxStat, vanilla_caps);
    base.intelligence = ClampCap(base.intelligence + step.intelligence, 1, kVanillaMaxStat, vanilla_caps);
}

bool CharacterGrowth::AdvanceOneLevel(entt::registry& reg, const sim::PrototypeDb& catalog, entt::entity member,
                                      StrView char_slug, const GrowthConfig& config, LevelUpSummary& summary,
                                      sim::EventBus* bus, const sim::RulePipelineRegistry* rules) const {
    if (member == entt::null || !reg.valid(member)) return false;
    auto& base = reg.get_or_emplace<systems::BaseAttributes>(member);
    if (config.vanilla_caps && base.level >= kVanillaMaxLevel) return false;

    const i64 next_level = base.level + 1;
    GrowthStep step = QueryStep(catalog, char_slug, next_level, config.vanilla_caps);
    if (!config.vanilla_caps && config.dragon_trial > 0) {
        step.hp = static_cast<i32>(
            systems::ScalePlayerLevelUpGain(step.hp, systems::ScalingFormula::Balanced, false, config.dragon_trial));
        step.ap = static_cast<i32>(
            systems::ScalePlayerLevelUpGain(step.ap, systems::ScalingFormula::Balanced, false, config.dragon_trial));
        step.power = static_cast<i32>(
            systems::ScalePlayerLevelUpGain(step.power, systems::ScalingFormula::Balanced, false, config.dragon_trial));
        step.defense = static_cast<i32>(systems::ScalePlayerLevelUpGain(step.defense, systems::ScalingFormula::Balanced,
                                                                        false, config.dragon_trial));
        step.agility = static_cast<i32>(systems::ScalePlayerLevelUpGain(step.agility, systems::ScalingFormula::Balanced,
                                                                        false, config.dragon_trial));
        step.intelligence = static_cast<i32>(systems::ScalePlayerLevelUpGain(
            step.intelligence, systems::ScalingFormula::Balanced, false, config.dragon_trial));
    }
    const std::array<std::pair<StrView, f64>, 3u> stat_params{{
        {"level", static_cast<f64>(next_level)},
        {"vanilla_caps", config.vanilla_caps ? 1.0 : 0.0},
        {"dragon_trial", static_cast<f64>(config.dragon_trial)},
    }};
    step.hp = static_cast<i32>(
        std::llround(scripting::EvaluateCharacterStat(rules, static_cast<f64>(step.hp), member, "hp", stat_params)));
    step.ap = static_cast<i32>(
        std::llround(scripting::EvaluateCharacterStat(rules, static_cast<f64>(step.ap), member, "ap", stat_params)));
    step.power = static_cast<i32>(std::llround(
        scripting::EvaluateCharacterStat(rules, static_cast<f64>(step.power), member, "power", stat_params)));
    step.defense = static_cast<i32>(std::llround(
        scripting::EvaluateCharacterStat(rules, static_cast<f64>(step.defense), member, "defense", stat_params)));
    step.agility = static_cast<i32>(std::llround(
        scripting::EvaluateCharacterStat(rules, static_cast<f64>(step.agility), member, "agility", stat_params)));
    step.intelligence = static_cast<i32>(std::llround(scripting::EvaluateCharacterStat(
        rules, static_cast<f64>(step.intelligence), member, "intelligence", stat_params)));

    base.level = next_level;
    ApplyStepStats(base, step, config.vanilla_caps);

    auto& book = reg.get_or_emplace<SkillBook>(member);
    for (u8 i = 0u; i < step.skill_count; ++i) {
        if (book.AddSkill(step.skills[i])) summary.unlocked_skills.push_back(step.skills[i]);
    }
    if (m_masters != nullptr) {
        const auto master_skills = m_masters->ApplyLevelUp(reg, member, config.vanilla_caps);
        for (const u32 sid : master_skills) {
            summary.unlocked_skills.push_back(sid);
        }
    }

    systems::MarkStatsDirty(reg, member);
    summary.new_level = next_level;
    ++summary.levels_gained;
    if (bus != nullptr) {
        bus->Emit<LevelGained>(LevelGained{.member = member, .new_level = next_level});
    }
    return true;
}

LevelUpSummary CharacterGrowth::GrantExp(entt::registry& reg, const sim::PrototypeDb& catalog, entt::entity member,
                                         StrView char_slug, i64 exp_gain, const GrowthConfig& config,
                                         sim::EventBus* bus, const sim::RulePipelineRegistry* rules) const {
    LevelUpSummary summary{.member = member};
    if (member == entt::null || !reg.valid(member)) return summary;
    auto& base = reg.get_or_emplace<systems::BaseAttributes>(member);
    summary.previous_level = base.level;
    summary.new_level = base.level;

    auto& xp = reg.get_or_emplace<ExperienceProgress>(member);
    const f64 scaled = std::max(0.0, static_cast<f64>(std::max<i64>(0, exp_gain)) * std::max(0.0, config.exp_scale));
    xp.total_exp += static_cast<i64>(std::llround(scaled));

    while (!config.vanilla_caps || base.level < kVanillaMaxLevel) {
        const i64 needed = ExpRequiredForLevel(catalog, char_slug, base.level + 1, config.vanilla_caps);
        if (xp.total_exp < needed) break;
        if (!AdvanceOneLevel(reg, catalog, member, char_slug, config, summary, bus, rules)) break;
    }

    if (summary.levels_gained > 0) {
        (void)systems::ResolveDirtyStats(reg);
        if (auto* vitals = reg.try_get<systems::Vitals>(member)) {
            if (const auto* resolved = reg.try_get<systems::ResolvedAttributes>(member)) {
                vitals->hp = resolved->max_hp;
                vitals->ap = resolved->max_ap;
            }
        }
    }
    return summary;
}

} // namespace bof3
