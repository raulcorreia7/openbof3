#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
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
consteval FieldSpec<Struct, T> F(std::string_view key, T Struct::* member, T min_val, T max_val) noexcept {
    return {key, member, min_val, max_val};
}

constexpr auto kDragonTierFields = std::make_tuple(
    F("max_tier", &DragonTierTuning::max_tier, 1, kWorldTierMax), F("hp_base", &DragonTierTuning::hp_base, 1.0, 2.0),
    F("ap_base", &DragonTierTuning::ap_base, 1.0, 2.0), F("core_base", &DragonTierTuning::core_base, 1.0, 2.0),
    F("def_base", &DragonTierTuning::def_base, 1.0, 2.0), F("agi_base", &DragonTierTuning::agi_base, 1.0, 2.0),
    F("ability_base", &DragonTierTuning::ability_base, 1.0, 2.0), F("exp_base", &DragonTierTuning::exp_base, 1.0, 3.0),
    F("currency_base", &DragonTierTuning::currency_base, 1.0, 3.0),
    F("rate_bonus_per_tier", &DragonTierTuning::rate_bonus_per_tier, 0, 100),
    F("pack_divisor", &DragonTierTuning::pack_divisor, 1, 20),
    F("boss_hp_per_tier", &DragonTierTuning::boss_hp_per_tier, 0.0, 0.5),
    F("boss_off_per_tier", &DragonTierTuning::boss_off_per_tier, 0.0, 0.5),
    F("enemy_crit_divisor", &DragonTierTuning::enemy_crit_divisor, 1, 20),
    F("enemy_crit_cap", &DragonTierTuning::enemy_crit_cap, 0, 50),
    F("enemy_status_per_tier", &DragonTierTuning::enemy_status_per_tier, 0.0, 5.0),
    F("party_offense_base", &DragonTierTuning::party_offense_base, 1.0, 2.0),
    F("party_defense_base", &DragonTierTuning::party_defense_base, 1.0, 2.0),
    F("party_heal_base", &DragonTierTuning::party_heal_base, 1.0, 2.0),
    F("party_growth_base", &DragonTierTuning::party_growth_base, 1.0, 2.0),
    F("party_buff_pct_per_tier", &DragonTierTuning::party_buff_pct_per_tier, 0.0, 25.0),
    F("party_crit_pct_per_tier", &DragonTierTuning::party_crit_pct_per_tier, 0.0, 10.0),
    F("party_agi_base", &DragonTierTuning::party_agi_base, 1.0, 2.0),
    F("party_ap_cost_base", &DragonTierTuning::party_ap_cost_base, 0.5, 1.5),
    F("post_game_log_coeff", &DragonTierTuning::post_game_log_coeff, 0.0, 1.0),
    F("post_game_log_knee", &DragonTierTuning::post_game_log_knee, 1.0, 500.0));

constexpr auto kEnemyTierFields = std::make_tuple(
    F("hp", &EnemyTierExponents::hp, 0.0, 3.0), F("ap", &EnemyTierExponents::ap, 0.0, 3.0),
    F("power", &EnemyTierExponents::power, 0.0, 3.0), F("defense", &EnemyTierExponents::defense, 0.0, 3.0),
    F("agility", &EnemyTierExponents::agility, 0.0, 3.0),
    F("intelligence", &EnemyTierExponents::intelligence, 0.0, 3.0),
    F("ability", &EnemyTierExponents::ability, 0.0, 3.0));

constexpr auto kScaleCurveFields = std::make_tuple(
    F("stat_tail_k", &ScaleCurveProfile::stat_tail_k, 0.0, 5.0),
    F("skill_cap_pct", &ScaleCurveProfile::skill_cap_pct, 0.0, 200.0),
    F("magic_cap_pct", &ScaleCurveProfile::magic_cap_pct, 0.0, 200.0),
    F("heal_cap_pct", &ScaleCurveProfile::heal_cap_pct, 0.0, 200.0),
    F("breath_cap_pct", &ScaleCurveProfile::breath_cap_pct, 0.0, 200.0),
    F("crit_cap_pct", &ScaleCurveProfile::crit_cap_pct, 0.0, 50.0),
    F("spell_crit_bonus_pct", &ScaleCurveProfile::spell_crit_bonus_pct, core::i32{0}, core::i32{25}),
    F("comeback_peak_pct", &ScaleCurveProfile::comeback_peak_pct, core::i32{0}, core::i32{100}),
    F("party_edge_pct", &ScaleCurveProfile::party_edge_pct, core::i32{0}, core::i32{50}),
    F("opposed_min_pct", &ScaleCurveProfile::opposed_min_pct, core::i64{25}, core::i64{100}),
    F("opposed_max_pct", &ScaleCurveProfile::opposed_max_pct, core::i64{100}, core::i64{300}),
    F("boss_pressure_mult", &ScaleCurveProfile::boss_pressure_mult, 0.5, 5.0),
    F("post_table_exp", &ScaleCurveProfile::post_table_exp, 0.5, 2.0),
    F("player_growth_pct", &ScaleCurveProfile::player_growth_pct, core::i32{50}, core::i32{300}),
    F("enemy_stat_mult", &ScaleCurveProfile::enemy_stat_mult, 0.25, 5.0),
    F("enemy_reward_mult", &ScaleCurveProfile::enemy_reward_mult, 0.1, 10.0),
    F("item_effect_mult", &ScaleCurveProfile::item_effect_mult, 0.25, 4.0),
    F("weapon_effect_mult", &ScaleCurveProfile::weapon_effect_mult, 0.25, 4.0),
    F("buff_max_bonus_pct", &ScaleCurveProfile::buff_max_bonus_pct, 0.0, 200.0),
    F("debuff_ratio_scale", &ScaleCurveProfile::debuff_ratio_scale, 0.0, 2.0),
    F("hit_evade_bias_pct", &ScaleCurveProfile::hit_evade_bias_pct, core::i32{-25}, core::i32{25}),
    F("status_hit_bias_pct", &ScaleCurveProfile::status_hit_bias_pct, core::i32{-25}, core::i32{25}),
    F("stat_leverage_mult", &ScaleCurveProfile::stat_leverage_mult, 0.25, 3.0),
    F("regen_mult", &ScaleCurveProfile::regen_mult, 0.1, 4.0),
    F("percent_hp_bonus_pct", &ScaleCurveProfile::percent_hp_bonus_pct, core::i32{0}, core::i32{50}),
    F("enemy_hp_mult", &ScaleCurveProfile::enemy_hp_mult, 0.25, 10.0),
    F("enemy_def_mult", &ScaleCurveProfile::enemy_def_mult, 0.25, 5.0),
    F("turn_speed_cap_pct", &ScaleCurveProfile::turn_speed_cap_pct, 0.0, 100.0),
    F("reprisal_bias_pct", &ScaleCurveProfile::reprisal_bias_pct, core::i32{-25}, core::i32{50}),
    F("spell_crit_dmg_pct", &ScaleCurveProfile::spell_crit_dmg_pct, core::i64{100}, core::i64{400}),
    F("mechanics_rate_mult", &ScaleCurveProfile::mechanics_rate_mult, 0.25, 4.0),
    F("ap_cost_mult", &ScaleCurveProfile::ap_cost_mult, 0.1, 3.0),
    F("dragon_ap_mult", &ScaleCurveProfile::dragon_ap_mult, 0.1, 3.0),
    F("formation_synergy_pct", &ScaleCurveProfile::formation_synergy_pct, core::i32{0}, core::i32{50}),
    F("weakness_mult", &ScaleCurveProfile::weakness_mult, 1.0, 3.0),
    F("resistance_pen_pct", &ScaleCurveProfile::resistance_pen_pct, core::i32{0}, core::i32{50}),
    F("status_resist_shift_pct", &ScaleCurveProfile::status_resist_shift_pct, core::i32{-25}, core::i32{25}));

constexpr auto kEnemyReferenceFields = std::make_tuple(
    F("hp_coeff", &EnemyReferenceTuning::hp_coeff, 0.1, 50.0), F("hp_exp", &EnemyReferenceTuning::hp_exp, 0.5, 3.0),
    F("ap_coeff", &EnemyReferenceTuning::ap_coeff, 0.1, 50.0), F("ap_exp", &EnemyReferenceTuning::ap_exp, 0.5, 3.0),
    F("pwr_low_slope", &EnemyReferenceTuning::pwr_low_slope, 0.1, 20.0),
    F("pwr_high_slope", &EnemyReferenceTuning::pwr_high_slope, 0.1, 30.0),
    F("def_slope", &EnemyReferenceTuning::def_slope, 0.1, 20.0),
    F("agi_slope", &EnemyReferenceTuning::agi_slope, 0.1, 20.0),
    F("int_coeff", &EnemyReferenceTuning::int_coeff, 0.1, 20.0), F("int_exp", &EnemyReferenceTuning::int_exp, 0.5, 3.0),
    F("archetype_min", &EnemyReferenceTuning::archetype_min, 0.1, 2.0),
    F("archetype_max", &EnemyReferenceTuning::archetype_max, 1.0, 10.0),
    F("linear_max_level", &EnemyReferenceTuning::linear_max_level, 1.0, 99.0),
    F("mid_slope", &EnemyReferenceTuning::mid_slope, 0.05, 2.0),
    F("post_slope", &EnemyReferenceTuning::post_slope, 0.02, 2.0));

constexpr auto kCombatBoundsFields = std::make_tuple(
    F("enemy_physical_opposed_max_pct", &CombatBoundsTuning::enemy_physical_opposed_max_pct, core::i64{100},
      core::i64{250}),
    F("enemy_magic_opposed_max_pct", &CombatBoundsTuning::enemy_magic_opposed_max_pct, core::i64{100}, core::i64{250}),
    F("buff_step_cap_pct", &CombatBoundsTuning::buff_step_cap_pct, core::i64{10}, core::i64{200}),
    F("debuff_cap_normal", &CombatBoundsTuning::debuff_cap_normal, core::i64{-90}, core::i64{-5}),
    F("debuff_cap_boss", &CombatBoundsTuning::debuff_cap_boss, core::i64{-90}, core::i64{-5}),
    F("boss_debuff_base_factor", &CombatBoundsTuning::boss_debuff_base_factor, 0.1, 1.5),
    F("drain_excess_cap", &CombatBoundsTuning::drain_excess_cap, 0.1, 5.0),
    F("drain_excess_half_k", &CombatBoundsTuning::drain_excess_half_k, 0.1, 10.0),
    F("enemy_spell_crit_dmg_pct", &CombatBoundsTuning::enemy_spell_crit_dmg_pct, core::i64{100}, core::i64{400}),
    F("dt_debuff_per_tier", &CombatBoundsTuning::dt_debuff_per_tier, 0.0, 0.2),
    F("tiny_stat_bump_threshold", &CombatBoundsTuning::tiny_stat_bump_threshold, 1.0, 2.0),
    F("enemy_spell_crit_dt_cap", &CombatBoundsTuning::enemy_spell_crit_dt_cap, core::i32{0}, core::i32{45}),
    F("enemy_exp_exp", &CombatBoundsTuning::enemy_exp_exp, 0.5, 4.0),
    F("enemy_currency_exp", &CombatBoundsTuning::enemy_currency_exp, 0.5, 4.0),
    F("boss_reward_bonus_pct", &CombatBoundsTuning::boss_reward_bonus_pct, core::i64{0}, core::i64{200}),
    F("enemy_turn_regen_normal_factor", &CombatBoundsTuning::enemy_turn_regen_normal_factor, 0.0, 2.0),
    F("enemy_turn_regen_boss_factor", &CombatBoundsTuning::enemy_turn_regen_boss_factor, 0.0, 2.0),
    F("crit_soft_knee_pct", &CombatBoundsTuning::crit_soft_knee_pct, core::i32{10}, core::i32{60}),
    F("max_non_guaranteed_crit_pct", &CombatBoundsTuning::max_non_guaranteed_crit_pct, core::i32{15}, core::i32{75}));

constexpr auto kDirectorModeFields =
    std::make_tuple(F("max_drift", &DirectorModeTuning::max_drift, 0, kWorldTierMax),
                    F("escalate_tension", &DirectorModeTuning::escalate_tension, 10, 500),
                    F("stomp_threshold", &DirectorModeTuning::stomp_threshold, 1, 20),
                    F("boss_clean_delta", &DirectorModeTuning::boss_clean_delta, 0, 200),
                    F("chain_step_battles", &DirectorModeTuning::chain_step_battles, 0, 30),
                    F("chain_tension_bonus", &DirectorModeTuning::chain_tension_bonus, 0, 100),
                    F("rest_relax_steps", &DirectorModeTuning::rest_relax_steps, 0, 5));

constexpr auto kEnemyOverrideFields = std::make_tuple(
    F("hp_mult", &EnemyScalingOverride::hp_mult, 0.05, 50.0), F("ap_mult", &EnemyScalingOverride::ap_mult, 0.05, 50.0),
    F("power_mult", &EnemyScalingOverride::power_mult, 0.05, 20.0),
    F("defense_mult", &EnemyScalingOverride::defense_mult, 0.05, 20.0),
    F("agility_mult", &EnemyScalingOverride::agility_mult, 0.05, 20.0),
    F("intelligence_mult", &EnemyScalingOverride::intelligence_mult, 0.05, 20.0),
    F("ability_mult", &EnemyScalingOverride::ability_mult, 0.05, 20.0),
    F("heal_mult", &EnemyScalingOverride::heal_mult, 0.05, 20.0),
    F("exp_mult", &EnemyScalingOverride::exp_mult, 0.0, 100.0),
    F("currency_mult", &EnemyScalingOverride::currency_mult, 0.0, 100.0),
    F("level_offset", &EnemyScalingOverride::level_offset, -99, 255));

constexpr std::array<std::pair<std::string_view, core::usize>, 5> kCurveNames = {
    {{"off", 0U}, {"balanced", 1U}, {"dynamic", 2U}, {"challenge", 3U}, {"overdrive", 4U}}};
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

bool Fail(std::string* error_out, std::string msg) {
    if (error_out != nullptr) *error_out = std::move(msg);
    return false;
}

template <typename T>
[[nodiscard]] bool ReadTypedNode(const core::toml::Value& node, T& out, T min_val, T max_val, std::string_view sec,
                                 std::string_view key, std::string* err) {
    if constexpr (std::is_floating_point_v<T>) {
        const auto v = node.AsF64();
        if (!v || !std::isfinite(*v))
            return Fail(err, std::string(sec) + "." + std::string(key) + ": expected finite number");
        if (*v < min_val || *v > max_val)
            return Fail(err, std::string(sec) + "." + std::string(key) + ": value out of range");
        out = static_cast<T>(*v);
    } else {
        const auto v = node.IsI64() ? node.AsI64() : std::nullopt;
        if (!v) return Fail(err, std::string(sec) + "." + std::string(key) + ": expected integer");
        if (*v < static_cast<core::i64>(min_val) || *v > static_cast<core::i64>(max_val)) {
            return Fail(err, std::string(sec) + "." + std::string(key) + ": integer out of range");
        }
        out = static_cast<T>(*v);
    }
    return true;
}

template <typename Struct, typename Tuple>
[[nodiscard]] bool ParseTableFields(const core::toml::Table& tbl, Struct& target, const Tuple& specs,
                                    std::string_view sec, std::string* err,
                                    core::Span<const std::string_view> skip_keys = {}, bool* any_applied = nullptr) {
    for (const auto& entry : tbl.entries) {
        const auto& key = entry.first;
        const auto& node = entry.second;
        if (std::ranges::find(skip_keys, std::string_view{key}) != skip_keys.end()) continue;
        bool matched = false;
        bool ok = true;
        std::apply(
            [&](const auto&... s) {
                (([&](const auto& spec) {
                     if (spec.key == key) {
                         matched = true;
                         ok = ReadTypedNode(node, target.*(spec.member), spec.min_val, spec.max_val, sec, key, err);
                     }
                 }(s)),
                 ...);
            },
            specs);
        if (!ok) return false;
        if (!matched) return Fail(err, std::string(sec) + ": unknown key '" + key + "'");
        if (any_applied != nullptr) *any_applied = true;
    }
    return true;
}

template <typename Struct, core::usize N, typename Tuple>
[[nodiscard]] bool ParseNamedSubtables(const core::toml::Table& parent,
                                       const std::array<std::pair<std::string_view, core::usize>, N>& names,
                                       std::array<Struct, N>& targets, const Tuple& specs, std::string_view parent_name,
                                       std::string* err) {
    for (const auto& [sub_name, node] : parent.entries) {
        const auto it = std::ranges::find_if(names, [&](const auto& p) { return p.first == sub_name; });
        if (it == names.end()) return Fail(err, std::string(parent_name) + ": unknown subsection '" + sub_name + "'");
        const auto* sub_tbl = node.AsTable();
        if (sub_tbl == nullptr) return Fail(err, std::string(parent_name) + "." + sub_name + ": expected table");
        if (!ParseTableFields(*sub_tbl, targets[it->second], specs, std::string(parent_name) + "." + sub_name, err)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool ParseEnemyRuleTarget(const core::toml::Table& tbl, const std::string& sec,
                                        ParsedEnemyScalingRule& rule, std::string* err) {
    int targets = 0;
    if (const auto* n = tbl.find("all")) {
        const auto b = n->AsBool();
        if (!b) return Fail(err, sec + ".all: expected boolean");
        if (*b) {
            rule.apply_all = true;
            ++targets;
        }
    }
    constexpr core::i64 kMaxEnemyTypeId = 255;
    constexpr core::i64 kMaxEncounterIdCount = 512;
    if (const auto* n = tbl.find("id")) {
        const auto v = n->IsI64() ? n->AsI64() : std::nullopt;
        if (!v || *v < 0 || *v > kMaxEnemyTypeId) return Fail(err, sec + ".id: expected integer in 0..255");
        rule.enemy_type = static_cast<core::u8>(*v);
        ++targets;
    }
    if (const auto* n = tbl.find("encounter_id")) {
        const auto v = n->IsI64() ? n->AsI64() : std::nullopt;
        if (!v || *v < 0 || *v >= kMaxEncounterIdCount) {
            return Fail(err, sec + ".encounter_id: expected integer in 0..511");
        }
        rule.encounter_id = static_cast<int>(*v);
        ++targets;
    }
    if (const auto* n = tbl.find("family")) {
        const auto s = n->AsString();
        if (!s || (*s != "dragon" && *s != "demon")) return Fail(err, sec + ".family: expected 'dragon' or 'demon'");
        rule.family = (*s == "dragon") ? EnemyFamily::Dragon : EnemyFamily::Demon;
        ++targets;
    }
    if (targets != 1) {
        return Fail(err, sec + ": specify exactly one target ('all = true', 'id', 'encounter_id', or 'family')");
    }
    return true;
}

[[nodiscard]] bool ParseEnemyRules(const core::toml::Array& entries, std::vector<ParsedEnemyScalingRule>& out,
                                   std::string* err) {
    constexpr std::array<std::string_view, 5> kMetaKeys = {"all", "id", "encounter_id", "family", "tier"};
    for (core::usize i = 0U; i < entries.size(); ++i) {
        const std::string sec = "enemies[" + std::to_string(i) + "]";
        const auto* tbl = entries[i].AsTable();
        if (tbl == nullptr) return Fail(err, sec + ": expected table");
        ParsedEnemyScalingRule rule{};
        if (!ParseEnemyRuleTarget(*tbl, sec, rule, err)) return false;
        if (const auto* n = tbl->find("tier")) {
            const auto s = n->AsString();
            const auto* const it =
                s ? std::ranges::find_if(kTierNames, [&](const auto& p) { return p.first == *s; }) : kTierNames.end();
            if (it == kTierNames.end()) return Fail(err, sec + ".tier: unknown tier name");
            rule.tier = static_cast<EnemyEncounterTier>(it->second);
        }
        bool any_override = false;
        if (!ParseTableFields(*tbl, rule.override_cfg, kEnemyOverrideFields, sec, err, kMetaKeys, &any_override)) {
            return false;
        }
        if (any_override) rule.override_cfg.active = true;
        out.push_back(rule);
    }
    return true;
}

template <typename Struct, typename Tuple>
void WriteSection(core::toml::Table& root, std::string_view header, const Struct& src, const Tuple& specs) {
    auto& dst = root.EnsureTable(header);
    std::apply(
        [&](const auto&... spec) {
            ((dst.Set(spec.key,
                      [&]() {
                          const auto& val = src.*(spec.member);
                          using T = std::remove_cvref_t<decltype(val)>;
                          if constexpr (std::is_floating_point_v<T>)
                              return core::toml::Value{static_cast<core::f64>(val)};
                          else if constexpr (std::is_same_v<T, bool>)
                              return core::toml::Value{val};
                          else
                              return core::toml::Value{static_cast<core::i64>(val)};
                      }())),
             ...);
        },
        specs);
}

[[nodiscard]] bool ParseTopLevelSection(std::string_view section, const core::toml::Value& node,
                                        ParsedScalingBundle& parsed, std::string* err) {
    if (section == "enemies") {
        const auto* arr = node.AsArray();
        return arr != nullptr ? ParseEnemyRules(*arr, parsed.enemy_rules, err)
                              : Fail(err, "enemies: expected array of tables");
    }
    const auto* tbl = node.AsTable();
    if (tbl == nullptr) return Fail(err, std::string(section) + ": expected table");
    if (section == "dragon_tier")
        return ParseTableFields(*tbl, parsed.config.dragon_tier, kDragonTierFields, section, err);
    if (section == "curves")
        return ParseNamedSubtables(*tbl, kCurveNames, parsed.config.curves, kScaleCurveFields, section, err);
    if (section == "enemy_tiers") {
        return ParseNamedSubtables(*tbl, kTierNames, parsed.config.enemy_tiers, kEnemyTierFields, section, err);
    }
    if (section == "enemy_reference") {
        return ParseTableFields(*tbl, parsed.config.enemy_reference, kEnemyReferenceFields, section, err);
    }
    if (section == "combat") return ParseTableFields(*tbl, parsed.config.combat, kCombatBoundsFields, section, err);
    if (section == "director") {
        return ParseNamedSubtables(*tbl, kDirectorNames, parsed.config.director, kDirectorModeFields, section, err);
    }
    return Fail(err, "unknown top-level section '" + std::string(section) + "'");
}

} // namespace

bool ParseScalingConfigTOML(std::string_view toml_text, const ScalingConfig& base_config,
                            ParsedScalingBundle& out_bundle, std::string* error_out) {
    const auto parsed_root = core::toml::ParseText(toml_text);
    if (!parsed_root) return Fail(error_out, std::string("TOML parse error: ") + parsed_root.error());

    ParsedScalingBundle parsed{};
    parsed.config = base_config;
    for (const auto& [k, node] : parsed_root->entries) {
        if (!ParseTopLevelSection(k, node, parsed, error_out)) return false;
    }
    if (parsed.config.enemy_reference.archetype_min > parsed.config.enemy_reference.archetype_max) {
        return Fail(error_out, "enemy_reference: archetype_min must be <= archetype_max");
    }
    out_bundle = std::move(parsed);
    return true;
}

void ApplyParsedScalingBundle(const ParsedScalingBundle& bundle, bool reset_enemy_overrides) noexcept {
    SetActiveScalingConfig(bundle.config);
    if (reset_enemy_overrides) ResetEnemyScalingOverrides();
    for (const ParsedEnemyScalingRule& rule : bundle.enemy_rules) {
        if (!rule.override_cfg.active) continue;
        if (rule.apply_all) SetGlobalEnemyScalingOverride(rule.override_cfg);
        if (rule.enemy_type) SetEnemyTypeScalingOverride(*rule.enemy_type, rule.override_cfg);
        if (rule.encounter_id) SetEncounterScalingOverride(*rule.encounter_id, rule.override_cfg);
        if (rule.family) SetFamilyScalingOverride(*rule.family, rule.override_cfg);
    }
}

std::string SerializeScalingConfigTOML(const ScalingConfig& config) {
    core::toml::Table root;
    WriteSection(root, "dragon_tier", config.dragon_tier, kDragonTierFields);
    for (const auto& [name, idx] : kCurveNames)
        WriteSection(root, "curves." + core::Str(name), config.curves[idx], kScaleCurveFields);
    for (const auto& [name, idx] : kTierNames) {
        WriteSection(root, "enemy_tiers." + core::Str(name), config.enemy_tiers[idx], kEnemyTierFields);
    }
    WriteSection(root, "enemy_reference", config.enemy_reference, kEnemyReferenceFields);
    WriteSection(root, "combat", config.combat, kCombatBoundsFields);
    for (const auto& [name, idx] : kDirectorNames) {
        WriteSection(root, "director." + core::Str(name), config.director[idx], kDirectorModeFields);
    }
    return "# Generated scaling configuration\n\n" + core::toml::Serialize(root);
}

} // namespace sim::scaling
