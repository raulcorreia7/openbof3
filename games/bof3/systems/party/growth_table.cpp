#include <bof3/systems/party/growth_table.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace bof3::party {
namespace {

using ::core::f64;
using ::core::literals::operator""_id;

constexpr i64 kDefaultStepExp = 120;
constexpr i64 kDefaultPost99StepExp = 16000;
constexpr i64 kPost99LevelWindow = 40;
constexpr f64 kPost99StepGrowthRate = 0.04;
constexpr i32 kFallbackHp = 8;
constexpr i32 kFallbackAp = 2;
constexpr i32 kFallbackCore = 1;
constexpr i32 kMinPost99HpGain = 4;

[[nodiscard]] i32 ScalePost99Stat(i32 base99, i64 over_levels, i32 minimum) noexcept {
    if (base99 <= 0) return minimum;
    const f64 ratio =
        1.0 - (0.35 * (static_cast<f64>(over_levels) / static_cast<f64>(over_levels + kPost99LevelWindow)));
    return std::max(minimum, static_cast<i32>(std::llround(static_cast<f64>(base99) * ratio)));
}

[[nodiscard]] i64 ClampViaRule(sim::RulePipelineRegistry* rules, ::core::FrameArena* arena, ::core::StrID pipeline,
                               i64 value, i64 floor_val) {
    const i64 floored = std::max(floor_val, value);
    if (rules == nullptr || arena == nullptr) return floored;
    const auto res = core::EvaluateArenaRule(*rules, *arena, pipeline, static_cast<f64>(floored));
    return std::max(floor_val, static_cast<i64>(std::llround(res.value)));
}

[[nodiscard]] i32 EvalStatGain(sim::RulePipelineRegistry* rules, ::core::FrameArena* arena, i32 gain,
                               ::core::StrID stat_tag, i64 next_level, CharacterId member) {
    if (rules == nullptr || arena == nullptr) return gain;
    const std::array<core::ArenaRuleParam, 1u> params{{
        {"level"_id, static_cast<f64>(next_level)},
    }};
    const auto res = core::EvaluateArenaRule(*rules, *arena, "character.stat"_id, static_cast<f64>(gain), stat_tag,
                                             params, member.Raw());
    return static_cast<i32>(std::llround(res.value));
}

void ApplyLevelStatGains(BaseAttributes& stats, const GrowthStep& step, const MasterStatDeltas& master_deltas,
                         sim::RulePipelineRegistry* rules, ::core::FrameArena* arena) {
    stats.max_hp = ClampViaRule(rules, arena, "bof3.stat_clamp_hp"_id, stats.max_hp + step.hp + master_deltas.hp, 1);
    stats.max_ap = ClampViaRule(rules, arena, "bof3.stat_clamp_hp"_id, stats.max_ap + step.ap + master_deltas.ap, 0);
    stats.power =
        ClampViaRule(rules, arena, "bof3.stat_clamp_pwr"_id, stats.power + step.power + master_deltas.power, 1);
    stats.defense =
        ClampViaRule(rules, arena, "bof3.stat_clamp_pwr"_id, stats.defense + step.defense + master_deltas.defense, 1);
    stats.agility =
        ClampViaRule(rules, arena, "bof3.stat_clamp_pwr"_id, stats.agility + step.agility + master_deltas.agility, 1);
    stats.intelligence = ClampViaRule(rules, arena, "bof3.stat_clamp_pwr"_id,
                                      stats.intelligence + step.intelligence + master_deltas.intelligence, 1);
}

} // namespace

GrowthStep GrowthService::ReadCatalogRow(const sim::PrototypeRecord& rec) {
    GrowthStep step{};
    step.from_catalog = true;
    step.exp_threshold = core::CatalogView::ReadI64(rec, "exp");
    step.step_exp = core::CatalogView::ReadI64(rec, "step");
    step.hp = core::CatalogView::ReadI32(rec, "hp");
    step.ap = core::CatalogView::ReadI32(rec, "ap");
    step.power =
        rec.numbers.contains("pwr") ? core::CatalogView::ReadI32(rec, "pwr") : core::CatalogView::ReadI32(rec, "power");
    step.defense = rec.numbers.contains("def") ? core::CatalogView::ReadI32(rec, "def")
                                               : core::CatalogView::ReadI32(rec, "defense");
    step.agility = rec.numbers.contains("agl") ? core::CatalogView::ReadI32(rec, "agl")
                                               : core::CatalogView::ReadI32(rec, "agility");
    step.intelligence = rec.numbers.contains("intel") ? core::CatalogView::ReadI32(rec, "intel")
                                                      : core::CatalogView::ReadI32(rec, "int");
    for (u8 i = 0u; i < 2u; ++i) {
        const u32 skill = core::CatalogView::ReadU32(rec, "skill_" + std::to_string(i));
        if (skill != 0u) step.skills[step.skill_count++] = skill;
    }
    return step;
}

GrowthStep GrowthService::FallbackStep(i64 level) noexcept {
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

GrowthStep GrowthService::ExtrapolatePost99(const GrowthStep& row99, i64 level) {
    const i64 over = std::max<i64>(1, level - kRetailMaxLevel);
    const i64 base_step = row99.step_exp > 0 ? row99.step_exp : kDefaultPost99StepExp;
    const f64 exp_mult = 1.0 + (kPost99StepGrowthRate * static_cast<f64>(over));
    const i64 step_exp = std::max<i64>(1, static_cast<i64>(std::llround(static_cast<f64>(base_step) * exp_mult)));

    GrowthStep out{};
    out.from_catalog = row99.from_catalog;
    out.step_exp = step_exp;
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

GrowthStep GrowthService::QueryStep(const core::CatalogView& catalog, StrView char_slug, i64 level) {
    const i64 target = std::max<i64>(1, level);
    if (const auto* rec = catalog.FindGrowthRow(char_slug, target)) {
        return ReadCatalogRow(*rec);
    }
    if (target <= kRetailMaxLevel) {
        return FallbackStep(target);
    }

    GrowthStep anchor = FallbackStep(kRetailMaxLevel);
    if (const auto* rec99 = catalog.FindGrowthRow(char_slug, kRetailMaxLevel)) {
        anchor = ReadCatalogRow(*rec99);
    } else if (const auto* rec98 = catalog.FindGrowthRow(char_slug, kRetailMaxLevel - 1)) {
        anchor = ReadCatalogRow(*rec98);
    }
    if (anchor.step_exp <= 0) {
        if (const auto* rec98 = catalog.FindGrowthRow(char_slug, kRetailMaxLevel - 1)) {
            const GrowthStep row98 = ReadCatalogRow(*rec98);
            if (row98.step_exp > 0) anchor.step_exp = row98.step_exp;
        }
    }
    return ExtrapolatePost99(anchor, target);
}

i64 GrowthService::ExpRequiredForLevel(const core::CatalogView& catalog, StrView char_slug, i64 level) {
    if (level <= 1) return 0;
    return QueryStep(catalog, char_slug, level).exp_threshold;
}

LevelUpSummary GrowthService::GrantExp(Character& member, const core::CatalogView& catalog, StrView char_slug,
                                       i64 exp_gain, sim::RulePipelineRegistry* rules, ::core::FrameArena* arena,
                                       CharacterId member_id) const {
    LevelUpSummary summary{.member = member_id};
    auto& prog = member.progression;
    auto& stats = member.base;
    summary.previous_level = prog.level;
    summary.new_level = prog.level;

    if (exp_gain > 0) {
        prog.total_exp += exp_gain;
    }

    while (true) {
        const i64 candidate_level = prog.level + 1;
        const i64 clamped_level = ClampViaRule(rules, arena, "bof3.stat_clamp_level"_id, candidate_level, 1);
        if (clamped_level <= prog.level) break;

        const i64 needed = ExpRequiredForLevel(catalog, char_slug, candidate_level);
        if (prog.total_exp < needed) {
            prog.exp_to_next = needed - prog.total_exp;
            break;
        }

        GrowthStep step = QueryStep(catalog, char_slug, candidate_level);
        step.hp = EvalStatGain(rules, arena, step.hp, "hp"_id, candidate_level, member_id);
        step.ap = EvalStatGain(rules, arena, step.ap, "ap"_id, candidate_level, member_id);
        step.power = EvalStatGain(rules, arena, step.power, "power"_id, candidate_level, member_id);
        step.defense = EvalStatGain(rules, arena, step.defense, "defense"_id, candidate_level, member_id);
        step.agility = EvalStatGain(rules, arena, step.agility, "agility"_id, candidate_level, member_id);
        step.intelligence =
            EvalStatGain(rules, arena, step.intelligence, "intelligence"_id, candidate_level, member_id);

        const MasterLevelUpOutcome master_out =
            m_masters != nullptr ? m_masters->ApplyLevelUp(member, member_id, rules, arena) : MasterLevelUpOutcome{};

        prog.level = candidate_level;
        stats.level = candidate_level;
        ApplyLevelStatGains(stats, step, master_out.applied_deltas, rules, arena);
        member.dirty_stats = true;

        for (u8 i = 0u; i < step.skill_count; ++i) {
            if (prog.AddAbility(step.skills[i])) {
                summary.unlocked_skills.push_back(step.skills[i]);
            }
        }
        for (const u32 sid : master_out.unlocked_skills) {
            summary.unlocked_skills.push_back(sid);
        }
        if (master_out.unlocked_special_reward != MasterSpecialRewardKind::None) {
            summary.unlocked_master_reward = master_out.unlocked_special_reward;
        }

        summary.new_level = prog.level;
        ++summary.levels_gained;
        const i64 next_needed = ExpRequiredForLevel(catalog, char_slug, prog.level + 1);
        prog.exp_to_next = std::max<i64>(0, next_needed - prog.total_exp);
    }

    return summary;
}

LevelUpSummary GrowthService::GrantExp(PartyRoster& roster, const core::CatalogView& catalog, CharacterId member,
                                       StrView char_slug, i64 exp_gain, sim::RulePipelineRegistry* rules,
                                       ::core::FrameArena* arena) const {
    auto* c = roster.Find(member);
    if (c == nullptr) return LevelUpSummary{.member = member};
    return GrantExp(*c, catalog, char_slug, exp_gain, rules, arena, member);
}

} // namespace bof3::party
