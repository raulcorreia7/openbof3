#include <engine/core/strings.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>
#include <tuple>
#include <type_traits>
#include <utility>

namespace sim::scaling {
namespace {
template <typename Struct, typename T> struct FieldSpec {
    std::string_view key;
    T Struct::* member;
    T min_val;
    T max_val;
};

template <typename Struct, typename T>
consteval FieldSpec<Struct, T> Field(std::string_view key, T Struct::* member, T min_val, T max_val) noexcept {
    return FieldSpec<Struct, T>{.key = key, .member = member, .min_val = min_val, .max_val = max_val};
}

constexpr auto kDragonTierFields = std::make_tuple(
    Field("max_tier", &DragonTierTuning::max_tier, 1, kWorldTierMax),
    Field("hp_base", &DragonTierTuning::hp_base, 1.0, 2.0), Field("ap_base", &DragonTierTuning::ap_base, 1.0, 2.0),
    Field("core_base", &DragonTierTuning::core_base, 1.0, 2.0),
    Field("def_base", &DragonTierTuning::def_base, 1.0, 2.0), Field("agi_base", &DragonTierTuning::agi_base, 1.0, 2.0),
    Field("ability_base", &DragonTierTuning::ability_base, 1.0, 2.0),
    Field("exp_base", &DragonTierTuning::exp_base, 1.0, 3.0),
    Field("currency_base", &DragonTierTuning::currency_base, 1.0, 3.0),
    Field("rate_bonus_per_tier", &DragonTierTuning::rate_bonus_per_tier, 0, 100),
    Field("pack_divisor", &DragonTierTuning::pack_divisor, 1, 20),
    Field("boss_hp_per_tier", &DragonTierTuning::boss_hp_per_tier, 0.0, 0.5),
    Field("boss_off_per_tier", &DragonTierTuning::boss_off_per_tier, 0.0, 0.5),
    Field("enemy_crit_divisor", &DragonTierTuning::enemy_crit_divisor, 1, 20),
    Field("enemy_crit_cap", &DragonTierTuning::enemy_crit_cap, 0, 50),
    Field("enemy_status_per_tier", &DragonTierTuning::enemy_status_per_tier, 0.0, 5.0),
    Field("party_offense_base", &DragonTierTuning::party_offense_base, 1.0, 2.0),
    Field("party_defense_base", &DragonTierTuning::party_defense_base, 1.0, 2.0),
    Field("party_heal_base", &DragonTierTuning::party_heal_base, 1.0, 2.0),
    Field("party_growth_base", &DragonTierTuning::party_growth_base, 1.0, 2.0),
    Field("party_buff_pct_per_tier", &DragonTierTuning::party_buff_pct_per_tier, 0.0, 25.0),
    Field("party_crit_pct_per_tier", &DragonTierTuning::party_crit_pct_per_tier, 0.0, 10.0),
    Field("party_agi_base", &DragonTierTuning::party_agi_base, 1.0, 2.0),
    Field("party_ap_cost_base", &DragonTierTuning::party_ap_cost_base, 0.5, 1.5),
    Field("post_game_log_coeff", &DragonTierTuning::post_game_log_coeff, 0.0, 1.0),
    Field("post_game_log_knee", &DragonTierTuning::post_game_log_knee, 1.0, 500.0));

constexpr auto kEnemyTierFields = std::make_tuple(
    Field("hp", &EnemyTierExponents::hp, 0.0, 3.0), Field("ap", &EnemyTierExponents::ap, 0.0, 3.0),
    Field("power", &EnemyTierExponents::power, 0.0, 3.0), Field("defense", &EnemyTierExponents::defense, 0.0, 3.0),
    Field("agility", &EnemyTierExponents::agility, 0.0, 3.0),
    Field("intelligence", &EnemyTierExponents::intelligence, 0.0, 3.0),
    Field("ability", &EnemyTierExponents::ability, 0.0, 3.0));

constexpr auto kScaleCurveFields = std::make_tuple(
    Field("stat_tail_k", &ScaleCurveProfile::stat_tail_k, 0.0, 5.0),
    Field("skill_cap_pct", &ScaleCurveProfile::skill_cap_pct, 0.0, 200.0),
    Field("magic_cap_pct", &ScaleCurveProfile::magic_cap_pct, 0.0, 200.0),
    Field("heal_cap_pct", &ScaleCurveProfile::heal_cap_pct, 0.0, 200.0),
    Field("breath_cap_pct", &ScaleCurveProfile::breath_cap_pct, 0.0, 200.0),
    Field("crit_cap_pct", &ScaleCurveProfile::crit_cap_pct, 0.0, 50.0),
    Field("spell_crit_bonus_pct", &ScaleCurveProfile::spell_crit_bonus_pct, core::i32{0}, core::i32{25}),
    Field("comeback_peak_pct", &ScaleCurveProfile::comeback_peak_pct, core::i32{0}, core::i32{100}),
    Field("party_edge_pct", &ScaleCurveProfile::party_edge_pct, core::i32{0}, core::i32{50}),
    Field("opposed_min_pct", &ScaleCurveProfile::opposed_min_pct, core::i64{25}, core::i64{100}),
    Field("opposed_max_pct", &ScaleCurveProfile::opposed_max_pct, core::i64{100}, core::i64{300}),
    Field("boss_pressure_mult", &ScaleCurveProfile::boss_pressure_mult, 0.5, 5.0),
    Field("post_table_exp", &ScaleCurveProfile::post_table_exp, 0.5, 2.0),
    Field("player_growth_pct", &ScaleCurveProfile::player_growth_pct, core::i32{50}, core::i32{300}),
    Field("enemy_stat_mult", &ScaleCurveProfile::enemy_stat_mult, 0.25, 5.0),
    Field("enemy_reward_mult", &ScaleCurveProfile::enemy_reward_mult, 0.1, 10.0),
    Field("item_effect_mult", &ScaleCurveProfile::item_effect_mult, 0.25, 4.0),
    Field("weapon_effect_mult", &ScaleCurveProfile::weapon_effect_mult, 0.25, 4.0),
    Field("buff_max_bonus_pct", &ScaleCurveProfile::buff_max_bonus_pct, 0.0, 200.0),
    Field("debuff_ratio_scale", &ScaleCurveProfile::debuff_ratio_scale, 0.0, 2.0),
    Field("hit_evade_bias_pct", &ScaleCurveProfile::hit_evade_bias_pct, core::i32{-25}, core::i32{25}),
    Field("status_hit_bias_pct", &ScaleCurveProfile::status_hit_bias_pct, core::i32{-25}, core::i32{25}),
    Field("stat_leverage_mult", &ScaleCurveProfile::stat_leverage_mult, 0.25, 3.0),
    Field("regen_mult", &ScaleCurveProfile::regen_mult, 0.1, 4.0),
    Field("percent_hp_bonus_pct", &ScaleCurveProfile::percent_hp_bonus_pct, core::i32{0}, core::i32{50}),
    Field("enemy_hp_mult", &ScaleCurveProfile::enemy_hp_mult, 0.25, 10.0),
    Field("enemy_def_mult", &ScaleCurveProfile::enemy_def_mult, 0.25, 5.0),
    Field("turn_speed_cap_pct", &ScaleCurveProfile::turn_speed_cap_pct, 0.0, 100.0),
    Field("reprisal_bias_pct", &ScaleCurveProfile::reprisal_bias_pct, core::i32{-25}, core::i32{50}),
    Field("spell_crit_dmg_pct", &ScaleCurveProfile::spell_crit_dmg_pct, core::i64{100}, core::i64{400}),
    Field("mechanics_rate_mult", &ScaleCurveProfile::mechanics_rate_mult, 0.25, 4.0),
    Field("ap_cost_mult", &ScaleCurveProfile::ap_cost_mult, 0.1, 3.0),
    Field("dragon_ap_mult", &ScaleCurveProfile::dragon_ap_mult, 0.1, 3.0),
    Field("formation_synergy_pct", &ScaleCurveProfile::formation_synergy_pct, core::i32{0}, core::i32{50}),
    Field("weakness_mult", &ScaleCurveProfile::weakness_mult, 1.0, 3.0),
    Field("resistance_pen_pct", &ScaleCurveProfile::resistance_pen_pct, core::i32{0}, core::i32{50}),
    Field("status_resist_shift_pct", &ScaleCurveProfile::status_resist_shift_pct, core::i32{-25}, core::i32{25}));

constexpr auto kEnemyReferenceFields =
    std::make_tuple(Field("hp_coeff", &EnemyReferenceTuning::hp_coeff, 0.1, 50.0),
                    Field("hp_exp", &EnemyReferenceTuning::hp_exp, 0.5, 3.0),
                    Field("ap_coeff", &EnemyReferenceTuning::ap_coeff, 0.1, 50.0),
                    Field("ap_exp", &EnemyReferenceTuning::ap_exp, 0.5, 3.0),
                    Field("pwr_low_slope", &EnemyReferenceTuning::pwr_low_slope, 0.1, 20.0),
                    Field("pwr_high_slope", &EnemyReferenceTuning::pwr_high_slope, 0.1, 30.0),
                    Field("def_slope", &EnemyReferenceTuning::def_slope, 0.1, 20.0),
                    Field("agi_slope", &EnemyReferenceTuning::agi_slope, 0.1, 20.0),
                    Field("int_coeff", &EnemyReferenceTuning::int_coeff, 0.1, 20.0),
                    Field("int_exp", &EnemyReferenceTuning::int_exp, 0.5, 3.0),
                    Field("archetype_min", &EnemyReferenceTuning::archetype_min, 0.1, 2.0),
                    Field("archetype_max", &EnemyReferenceTuning::archetype_max, 1.0, 10.0),
                    Field("linear_max_level", &EnemyReferenceTuning::linear_max_level, 1.0, 99.0),
                    Field("mid_slope", &EnemyReferenceTuning::mid_slope, 0.05, 2.0),
                    Field("post_slope", &EnemyReferenceTuning::post_slope, 0.02, 2.0));

constexpr auto kCombatBoundsFields = std::make_tuple(
    Field("enemy_physical_opposed_max_pct", &CombatBoundsTuning::enemy_physical_opposed_max_pct, core::i64{100},
          core::i64{250}),
    Field("enemy_magic_opposed_max_pct", &CombatBoundsTuning::enemy_magic_opposed_max_pct, core::i64{100},
          core::i64{250}),
    Field("buff_step_cap_pct", &CombatBoundsTuning::buff_step_cap_pct, core::i64{10}, core::i64{200}),
    Field("debuff_cap_normal", &CombatBoundsTuning::debuff_cap_normal, core::i64{-90}, core::i64{-5}),
    Field("debuff_cap_boss", &CombatBoundsTuning::debuff_cap_boss, core::i64{-90}, core::i64{-5}),
    Field("boss_debuff_base_factor", &CombatBoundsTuning::boss_debuff_base_factor, 0.1, 1.5),
    Field("drain_excess_cap", &CombatBoundsTuning::drain_excess_cap, 0.1, 5.0),
    Field("drain_excess_half_k", &CombatBoundsTuning::drain_excess_half_k, 0.1, 10.0),
    Field("enemy_spell_crit_dmg_pct", &CombatBoundsTuning::enemy_spell_crit_dmg_pct, core::i64{100}, core::i64{400}),
    Field("dt_debuff_per_tier", &CombatBoundsTuning::dt_debuff_per_tier, 0.0, 0.2),
    Field("tiny_stat_bump_threshold", &CombatBoundsTuning::tiny_stat_bump_threshold, 1.0, 2.0),
    Field("enemy_spell_crit_dt_cap", &CombatBoundsTuning::enemy_spell_crit_dt_cap, core::i32{0}, core::i32{45}),
    Field("enemy_exp_exp", &CombatBoundsTuning::enemy_exp_exp, 0.5, 4.0),
    Field("enemy_currency_exp", &CombatBoundsTuning::enemy_currency_exp, 0.5, 4.0),
    Field("boss_reward_bonus_pct", &CombatBoundsTuning::boss_reward_bonus_pct, core::i64{0}, core::i64{200}),
    Field("enemy_turn_regen_normal_factor", &CombatBoundsTuning::enemy_turn_regen_normal_factor, 0.0, 2.0),
    Field("enemy_turn_regen_boss_factor", &CombatBoundsTuning::enemy_turn_regen_boss_factor, 0.0, 2.0),
    Field("crit_soft_knee_pct", &CombatBoundsTuning::crit_soft_knee_pct, core::i32{10}, core::i32{60}),
    Field("max_non_guaranteed_crit_pct", &CombatBoundsTuning::max_non_guaranteed_crit_pct, core::i32{15},
          core::i32{75}));

constexpr auto kDirectorModeFields =
    std::make_tuple(Field("max_drift", &DirectorModeTuning::max_drift, 0, kWorldTierMax),
                    Field("escalate_tension", &DirectorModeTuning::escalate_tension, 10, 500),
                    Field("stomp_threshold", &DirectorModeTuning::stomp_threshold, 1, 20),
                    Field("boss_clean_delta", &DirectorModeTuning::boss_clean_delta, 0, 200),
                    Field("chain_step_battles", &DirectorModeTuning::chain_step_battles, 0, 30),
                    Field("chain_tension_bonus", &DirectorModeTuning::chain_tension_bonus, 0, 100),
                    Field("rest_relax_steps", &DirectorModeTuning::rest_relax_steps, 0, 5));

constexpr auto kEnemyOverrideFields =
    std::make_tuple(Field("hp_mult", &EnemyScalingOverride::hp_mult, 0.05, 50.0),
                    Field("ap_mult", &EnemyScalingOverride::ap_mult, 0.05, 50.0),
                    Field("power_mult", &EnemyScalingOverride::power_mult, 0.05, 20.0),
                    Field("defense_mult", &EnemyScalingOverride::defense_mult, 0.05, 20.0),
                    Field("agility_mult", &EnemyScalingOverride::agility_mult, 0.05, 20.0),
                    Field("intelligence_mult", &EnemyScalingOverride::intelligence_mult, 0.05, 20.0),
                    Field("ability_mult", &EnemyScalingOverride::ability_mult, 0.05, 20.0),
                    Field("heal_mult", &EnemyScalingOverride::heal_mult, 0.05, 20.0),
                    Field("exp_mult", &EnemyScalingOverride::exp_mult, 0.0, 100.0),
                    Field("currency_mult", &EnemyScalingOverride::currency_mult, 0.0, 100.0),
                    Field("level_offset", &EnemyScalingOverride::level_offset, -99, 255));

constexpr std::array<std::pair<std::string_view, core::usize>, 5> kCurveNames = {{
    {"off", 0U},
    {"balanced", 1U},
    {"dynamic", 2U},
    {"challenge", 3U},
    {"overdrive", 4U},
}};

constexpr std::array<std::pair<std::string_view, core::usize>, 5> kTierNames = {{
    {"normal", static_cast<core::usize>(EnemyEncounterTier::Normal)},
    {"scripted_event", static_cast<core::usize>(EnemyEncounterTier::ScriptedEvent)},
    {"mini_boss", static_cast<core::usize>(EnemyEncounterTier::MiniBoss)},
    {"major_boss", static_cast<core::usize>(EnemyEncounterTier::MajorBoss)},
    {"super_boss", static_cast<core::usize>(EnemyEncounterTier::SuperBoss)},
}};

constexpr std::array<std::pair<std::string_view, core::usize>, 4> kDirectorNames = {{
    {"off", static_cast<core::usize>(kDirectorOff)},
    {"gentle", static_cast<core::usize>(kDirectorGentle)},
    {"standard", static_cast<core::usize>(kDirectorStandard)},
    {"aggressive", static_cast<core::usize>(kDirectorAggressive)},
}};

void SetError(std::string* error_out, std::string msg) {
    if (error_out != nullptr) {
        *error_out = std::move(msg);
    }
}

template <typename T>
[[nodiscard]] bool ReadTypedNode(const toml::node& node, T& out, T min_val, T max_val, std::string_view section,
                                 std::string_view key, std::string* error_out) {
    if constexpr (std::is_floating_point_v<T>) {
        const auto val = node.value<double>();
        if (!val || !std::isfinite(*val)) {
            SetError(error_out, std::string(section) + "." + std::string(key) + ": expected finite number");
            return false;
        }
        if (*val < min_val || *val > max_val) {
            SetError(error_out, std::string(section) + "." + std::string(key) + ": value out of range");
            return false;
        }
        out = static_cast<T>(*val);
        return true;
    } else {
        if (!node.is_integer()) {
            SetError(error_out, std::string(section) + "." + std::string(key) + ": expected integer");
            return false;
        }
        const auto val = node.value<core::i64>();
        if (!val || *val < static_cast<core::i64>(min_val) || *val > static_cast<core::i64>(max_val)) {
            SetError(error_out, std::string(section) + "." + std::string(key) + ": integer out of range");
            return false;
        }
        out = static_cast<T>(*val);
        return true;
    }
}

template <typename Struct, typename Tuple, core::usize... Is>
[[nodiscard]] bool TryApplyFieldImpl(std::string_view key, const toml::node& node, Struct& target, const Tuple& specs,
                                     std::string_view section, bool& matched, std::string* error_out,
                                     std::index_sequence<Is...>) {
    bool ok = true;
    auto check_one = [&](const auto& spec) {
        if (spec.key == key) {
            matched = true;
            ok = ReadTypedNode(node, target.*(spec.member), spec.min_val, spec.max_val, section, key, error_out);
        }
    };
    (check_one(std::get<Is>(specs)), ...);
    return ok;
}

constexpr core::usize kEnemyRuleMetaKeyCount = 5U;
constexpr core::i64 kMaxEnemyTypeId = 255;
constexpr core::i64 kMaxEncounterIdCount = 512;
constexpr int kTomlFloatPrecision = 15;

template <typename Struct, typename Tuple>
[[nodiscard]] bool ParseTableFields(const toml::table& tbl, Struct& target, const Tuple& specs,
                                    std::string_view section, std::string* error_out,
                                    const std::array<std::string_view, kEnemyRuleMetaKeyCount>* skip_keys = nullptr,
                                    bool* any_field_applied = nullptr) {
    constexpr core::usize kCount = std::tuple_size_v<Tuple>;
    for (const auto& [k, node] : tbl) {
        const std::string_view key = k.str();
        if (skip_keys != nullptr) {
            bool skipped = false;
            for (const std::string_view sk : *skip_keys) {
                if (!sk.empty() && sk == key) {
                    skipped = true;
                    break;
                }
            }
            if (skipped) {
                continue;
            }
        }
        bool matched = false;
        if (!TryApplyFieldImpl(key, node, target, specs, section, matched, error_out,
                               std::make_index_sequence<kCount>{})) {
            return false;
        }
        if (!matched) {
            SetError(error_out, std::string(section) + ": unknown key '" + std::string(key) + "'");
            return false;
        }
        if (any_field_applied != nullptr) {
            *any_field_applied = true;
        }
    }
    return true;
}

template <typename Struct, core::usize N, typename Tuple>
[[nodiscard]] bool ParseNamedSubtables(const toml::table& parent,
                                       const std::array<std::pair<std::string_view, core::usize>, N>& names,
                                       std::array<Struct, N>& targets, const Tuple& specs, std::string_view parent_name,
                                       std::string* error_out) {
    for (const auto& [k, node] : parent) {
        const std::string_view sub_name = k.str();
        std::optional<core::usize> found_idx;
        for (const auto& [known_name, idx] : names) {
            if (known_name == sub_name) {
                found_idx = idx;
                break;
            }
        }
        if (!found_idx) {
            SetError(error_out, std::string(parent_name) + ": unknown subsection '" + std::string(sub_name) + "'");
            return false;
        }
        const auto* sub_tbl = node.as_table();
        if (sub_tbl == nullptr) {
            SetError(error_out, std::string(parent_name) + "." + std::string(sub_name) + ": expected table");
            return false;
        }
        const std::string sec_label = std::string(parent_name) + "." + std::string(sub_name);
        if (!ParseTableFields(*sub_tbl, targets[*found_idx], specs, sec_label, error_out)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::optional<EnemyEncounterTier> ParseTierName(std::string_view name) noexcept {
    for (const auto& [known, idx] : kTierNames) {
        if (known == name) {
            return static_cast<EnemyEncounterTier>(idx);
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<EnemyFamily> ParseFamilyName(std::string_view name) noexcept {
    if (name == "dragon") {
        return EnemyFamily::Dragon;
    }
    if (name == "demon") {
        return EnemyFamily::Demon;
    }
    return std::nullopt;
}

[[nodiscard]] bool ParseEnemyRuleTarget(const toml::table& tbl, const std::string& sec, ParsedEnemyScalingRule& rule,
                                        std::string* error_out) {
    int target_count = 0;
    if (const auto* n = tbl.get("all")) {
        const auto b = n->value<bool>();
        if (!b) {
            SetError(error_out, sec + ".all: expected boolean");
            return false;
        }
        if (*b) {
            rule.apply_all = true;
            ++target_count;
        }
    }
    if (const auto* n = tbl.get("id")) {
        const auto v = n->value<core::i64>();
        if (!n->is_integer() || !v || *v < 0 || *v > kMaxEnemyTypeId) {
            SetError(error_out, sec + ".id: expected integer in 0..255");
            return false;
        }
        rule.enemy_type = static_cast<core::u8>(*v);
        ++target_count;
    }
    if (const auto* n = tbl.get("encounter_id")) {
        const auto v = n->value<core::i64>();
        if (!n->is_integer() || !v || *v < 0 || *v >= kMaxEncounterIdCount) {
            SetError(error_out, sec + ".encounter_id: expected integer in 0..511");
            return false;
        }
        rule.encounter_id = static_cast<int>(*v);
        ++target_count;
    }
    if (const auto* n = tbl.get("family")) {
        const auto s = n->value<std::string_view>();
        const auto fam = s ? ParseFamilyName(*s) : std::nullopt;
        if (!fam) {
            SetError(error_out, sec + ".family: expected 'dragon' or 'demon'");
            return false;
        }
        rule.family = fam;
        ++target_count;
    }
    if (target_count != 1) {
        SetError(error_out, sec + ": specify exactly one target ('all = true', 'id', "
                                  "'encounter_id', or 'family')");
        return false;
    }
    return true;
}

[[nodiscard]] bool ParseEnemyRules(const toml::array& entries, std::vector<ParsedEnemyScalingRule>& out,
                                   std::string* error_out) {
    constexpr std::array<std::string_view, kEnemyRuleMetaKeyCount> kMetaKeys = {
        "all", "id", "encounter_id", "family", "tier",
    };
    for (core::usize i = 0U; i < entries.size(); ++i) {
        const auto* tbl = entries[i].as_table();
        const std::string sec = "enemies[" + std::to_string(i) + "]";
        if (tbl == nullptr) {
            SetError(error_out, sec + ": expected table");
            return false;
        }
        ParsedEnemyScalingRule rule{};
        if (!ParseEnemyRuleTarget(*tbl, sec, rule, error_out)) {
            return false;
        }
        if (const auto* n = tbl->get("tier")) {
            const auto s = n->value<std::string_view>();
            const auto t = s ? ParseTierName(*s) : std::nullopt;
            if (!t) {
                SetError(error_out, sec + ".tier: unknown tier name");
                return false;
            }
            rule.tier = t;
        }
        bool any_override = false;
        if (!ParseTableFields(*tbl, rule.override_cfg, kEnemyOverrideFields, sec, error_out, &kMetaKeys,
                              &any_override)) {
            return false;
        }
        if (any_override) {
            rule.override_cfg.active = true;
        }
        out.push_back(rule);
    }
    return true;
}

template <typename T> void WriteTomlValue(core::Str& out, const T& val) {
    if constexpr (std::is_floating_point_v<T>) {
        const core::usize start = out.size();
        core::AppendFloat(out, val, kTomlFloatPrecision);
        const core::StrView num = core::StrView{out}.substr(start);
        if (num.find('.') == core::StrView::npos && num.find('e') == core::StrView::npos &&
            num.find('E') == core::StrView::npos) {
            out += ".0";
        }
    } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, bool>) {
        out += val ? "true" : "false";
    } else if constexpr (std::is_integral_v<T>) {
        core::AppendInt(out, val);
    } else {
        out += val;
    }
}

template <typename Struct, typename Tuple, core::usize... Is>
void WriteTableFieldsImpl(core::Str& out, const Struct& src, const Tuple& specs, std::index_sequence<Is...>) {
    auto write_one = [&](const auto& spec) {
        out.append(spec.key);
        out.append(" = ");
        WriteTomlValue(out, src.*(spec.member));
        out.push_back('\n');
    };
    (write_one(std::get<Is>(specs)), ...);
}

template <typename Struct, typename Tuple>
void WriteSection(core::Str& out, std::string_view header, const Struct& src, const Tuple& specs) {
    out.push_back('[');
    out.append(header);
    out.append("]\n");
    WriteTableFieldsImpl(out, src, specs, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
    out.push_back('\n');
}

[[nodiscard]] bool ParseTopLevelSection(std::string_view section, const toml::node& node, ParsedScalingBundle& parsed,
                                        std::string* error_out) {
    if (section == "enemies") {
        const auto* arr = node.as_array();
        if (arr == nullptr) {
            SetError(error_out, "enemies: expected array of tables");
            return false;
        }
        return ParseEnemyRules(*arr, parsed.enemy_rules, error_out);
    }
    const auto* tbl = node.as_table();
    if (tbl == nullptr) {
        SetError(error_out, std::string(section) + ": expected table");
        return false;
    }
    if (section == "dragon_tier") {
        return ParseTableFields(*tbl, parsed.config.dragon_tier, kDragonTierFields, "dragon_tier", error_out);
    }
    if (section == "curves") {
        return ParseNamedSubtables(*tbl, kCurveNames, parsed.config.curves, kScaleCurveFields, "curves", error_out);
    }
    if (section == "enemy_tiers") {
        return ParseNamedSubtables(*tbl, kTierNames, parsed.config.enemy_tiers, kEnemyTierFields, "enemy_tiers",
                                   error_out);
    }
    if (section == "enemy_reference") {
        return ParseTableFields(*tbl, parsed.config.enemy_reference, kEnemyReferenceFields, "enemy_reference",
                                error_out);
    }
    if (section == "combat") {
        return ParseTableFields(*tbl, parsed.config.combat, kCombatBoundsFields, "combat", error_out);
    }
    if (section == "director") {
        return ParseNamedSubtables(*tbl, kDirectorNames, parsed.config.director, kDirectorModeFields, "director",
                                   error_out);
    }
    SetError(error_out, "unknown top-level section '" + std::string(section) + "'");
    return false;
}

} // namespace

bool ParseScalingConfigTOML(std::string_view toml_text, const ScalingConfig& base_config,
                            ParsedScalingBundle& out_bundle, std::string* error_out) {
    toml::table root;
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        SetError(error_out, std::string("TOML parse error: ") + std::string(err.description()));
        return false;
    }

    ParsedScalingBundle parsed{};
    parsed.config = base_config;

    for (const auto& [k, node] : root) {
        if (!ParseTopLevelSection(k.str(), node, parsed, error_out)) {
            return false;
        }
    }

    if (parsed.config.enemy_reference.archetype_min > parsed.config.enemy_reference.archetype_max) {
        SetError(error_out, "enemy_reference: archetype_min must be <= archetype_max");
        return false;
    }

    out_bundle = std::move(parsed);
    return true;
}

bool ValidateScalingConfigTOML(std::string_view toml_text, std::string* error_out) {
    ParsedScalingBundle parsed{};
    return ParseScalingConfigTOML(toml_text, DefaultScalingConfig(), parsed, error_out);
}

void ApplyParsedScalingBundle(const ParsedScalingBundle& bundle, bool reset_enemy_overrides) noexcept {
    SetActiveScalingConfig(bundle.config);
    if (reset_enemy_overrides) {
        ResetEnemyScalingOverrides();
    }
    for (const ParsedEnemyScalingRule& rule : bundle.enemy_rules) {
        if (!rule.override_cfg.active) {
            continue;
        }
        if (rule.apply_all) {
            SetGlobalEnemyScalingOverride(rule.override_cfg);
        }
        if (rule.enemy_type) {
            SetEnemyTypeScalingOverride(*rule.enemy_type, rule.override_cfg);
        }
        if (rule.encounter_id) {
            SetEncounterScalingOverride(*rule.encounter_id, rule.override_cfg);
        }
        if (rule.family) {
            SetFamilyScalingOverride(*rule.family, rule.override_cfg);
        }
    }
}

std::string SerializeScalingConfigTOML(const ScalingConfig& config) {
    core::Str out = "# Generated scaling configuration\n\n";
    WriteSection(out, "dragon_tier", config.dragon_tier, kDragonTierFields);
    for (const auto& [name, idx] : kCurveNames) {
        WriteSection(out, "curves." + core::Str(name), config.curves[idx], kScaleCurveFields);
    }
    for (const auto& [name, idx] : kTierNames) {
        WriteSection(out, "enemy_tiers." + core::Str(name), config.enemy_tiers[idx], kEnemyTierFields);
    }
    WriteSection(out, "enemy_reference", config.enemy_reference, kEnemyReferenceFields);
    WriteSection(out, "combat", config.combat, kCombatBoundsFields);
    for (const auto& [name, idx] : kDirectorNames) {
        WriteSection(out, "director." + core::Str(name), config.director[idx], kDirectorModeFields);
    }
    return out;
}

} // namespace sim::scaling
