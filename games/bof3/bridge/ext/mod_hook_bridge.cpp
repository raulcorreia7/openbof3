#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"

#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/mod_hook_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <utility>
#include <vector>

namespace bof3::bridge {
namespace {

using ::core::f64;
using ::core::Str;
using ::core::StrID;

ModHostBinding s_host{};

constexpr i32 kToggleBitMaskBits = 64;
static_assert(kMaxHookFixId <= kToggleBitMaskBits && kMaxHookFeatureId <= kToggleBitMaskBits,
              "Toggle bitmasks store fix and feature flags in uint64_t");

[[nodiscard]] const ModHook* FindIndexed(std::span<const ::core::i16> index, std::span<const ModHook> entries,
                                         i32 id) noexcept {
    if (id < 0 || static_cast<usize>(id) >= index.size()) return nullptr;
    const i32 pos = index[static_cast<usize>(id)];
    return (pos >= 0 && static_cast<usize>(pos) < entries.size()) ? &entries[static_cast<usize>(pos)] : nullptr;
}

[[nodiscard]] const ModHook* FindById(std::span<const ModHook> entries, i32 id) noexcept {
    for (const ModHook& entry : entries) {
        if (std::cmp_equal(entry.id, id)) return &entry;
    }
    return nullptr;
}

[[nodiscard]] f64 ScalarToNumber(std::span<const sim::LuauScalar> args, usize index, f64 fallback = 0.0) noexcept {
    if (index >= args.size()) return fallback;
    if (const auto* n = std::get_if<f64>(&args[index]); n != nullptr && std::isfinite(*n)) return *n;
    if (const auto* b = std::get_if<bool>(&args[index]); b != nullptr) return *b ? 1.0 : 0.0;
    return fallback;
}

[[nodiscard]] Str ScalarToString(std::span<const sim::LuauScalar> args, usize index) {
    if (index >= args.size()) return {};
    if (const auto* s = std::get_if<Str>(&args[index]); s != nullptr) return *s;
    return {};
}

[[nodiscard]] i64 ClampToRange(const ModHook& hook, std::span<const i64> args, i64 candidate, i64 original) noexcept {
    if (hook.has_range == 0u || candidate == original) return candidate;
    const ModHookRange range = ResolveModHookRange(hook, args);
    if (candidate < range.low || candidate > range.high) return original;
    return candidate;
}

} // namespace

const ModHook* FindModHook(i32 id) noexcept {
    return FindIndexed(kModHookIndex, kModHooks, id);
}

const ModHook* FindModFunc(i32 id) noexcept {
    return FindIndexed(kModFuncIndex, kModFuncs, id);
}

const ModHook* FindModFix(i32 id) noexcept {
    return FindById(kModFixes, id);
}

const ModHook* FindModFeature(i32 id) noexcept {
    return FindById(kModFeatures, id);
}

ModHookRange ResolveModHookRange(const ModHook& hook, std::span<const i64> args) noexcept {
    const i64 high =
        (hook.range_max_arg < args.size()) ? std::min(hook.range_max, args[hook.range_max_arg]) : hook.range_max;
    return {hook.range_min, high};
}

bool UnpackModHookArgs(const ModHook& hook, std::va_list args, std::span<i64> out, u8* out_count) noexcept {
    const usize count = hook.argc;
    if (count > out.size()) return false;
    for (usize i = 0u; i < count; ++i) {
        if (hook.arg_types[i] == MOD_ARG_FLAGS) return false;
        out[i] = va_arg(args, int);
    }
    if (out_count != nullptr) *out_count = static_cast<u8>(count);
    return true;
}

StrView RulePipelineForHookApi(StrView api) noexcept {
    if (api == "battle.damage") return "battle.damage";
    if (api == "battle.crit_chance") return "battle.crit";
    if (api == "battle.hit_chance") return "battle.hit";
    if (api == "battle.turn_speed") return "battle.turn_speed";
    if (api == "battle.preemptive_turn") return "battle.ex_turn";
    if (api == "battle.escape_chance") return "battle.escape";
    if (api == "battle.drop_chance") return "battle.drop_pity";
    if (api == "battle.turn_regen_hp" || api == "battle.turn_regen_ap") return "battle.turn_regen";
    if (api == "battle.enemy_stat") return "battle.enemy_stat";
    if (api == "reward.exp" || api == "battle.enemy_exp") return "battle.exp";
    if (api == "reward.zenny") return "battle.zenny";
    if (api == "party.level_up") return "master.stat_delta";
    if (api == "field.encounter") return "field.encounter_rate";
    if (api == "shop.price_buy") return "shop.buy_price";
    if (api == "shop.price_sell") return "shop.sell_price";
    if (api == "dragon.ap_cost" || api == "battle.dragon_ap_cost") return "dragon.ap_drain";
    if (api == "limit.hp") return "bof3.stat_clamp_hp";
    if (api == "limit.stat") return "bof3.stat_clamp_pwr";
    if (api == "limit.item") return "bof3.stack_limit";
    if (api == "limit.zenny") return "bof3.zenny_limit";
    return {};
}

void BindModHost(const ModHostBinding& binding) noexcept {
    s_host = binding;
    if (binding.vanilla) s_host.policy = kVanillaPolicy;
    s_host.vanilla = s_host.policy.IsVanilla();
    HookSystem::SetEnhancementPolicy(s_host.policy);
    ApplyModToggles();
}

void ClearModHost() noexcept {
    s_host = {};
    HookSystem::ClearModToggles();
}

ModHostBinding ActiveModHost() noexcept {
    return s_host;
}

void ApplyModToggles() noexcept {
    HookSystem::ClearModToggles();
    if (!s_host.policy.mod_hooks || s_host.luau == nullptr) return;
    for (const ModHook& fix : kModFixes) {
        if (fix.api == nullptr) continue;
        const auto [val, handled] = s_host.luau->InvokeGameHook(fix.api, 0.0);
        if (handled) {
            HookSystem::SetToggle(HookToggleDomain::Fix, HookToggleLayer::Mod, fix.id, val != 0.0);
        }
    }
    for (const ModHook& feature : kModFeatures) {
        if (feature.api == nullptr) continue;
        const auto [val, handled] = s_host.luau->InvokeGameHook(feature.api, 0.0);
        if (handled) {
            HookSystem::SetToggle(HookToggleDomain::Feature, HookToggleLayer::Mod, feature.id, val != 0.0);
        }
    }
}

i64 DispatchModValue(i32 id, i64 value, std::va_list context) noexcept {
    if (!s_host.policy.mod_hooks || (s_host.luau == nullptr && s_host.rules == nullptr)) return value;
    const ModHook* hook = FindModHook(id);
    if (hook == nullptr || hook->kind != MOD_HOOK_VALUE || hook->api == nullptr) return value;

    std::array<i64, MOD_HOOK_MAX_ARGS> args{};
    u8 argc = 0u;
    if (!UnpackModHookArgs(*hook, context, args, &argc)) return value;
    const std::span<const i64> arg_span{args.data(), argc};

    i64 current = value;
    const StrView pipeline = RulePipelineForHookApi(hook->api);
    if (!pipeline.empty() && s_host.rules != nullptr) {
        std::array<std::pair<StrView, f64>, MOD_HOOK_MAX_ARGS> params{};
        usize param_count = 0u;
        for (usize i = 0u; i < argc; ++i) {
            if (hook->args[i] != nullptr) {
                params[param_count++] = {StrView{hook->args[i]}, static_cast<f64>(args[i])};
            }
        }
        const sim_rules::RuleLimits limits = s_host.policy.extended_limits ? sim_rules::RuleLimits::UnlockedModern()
                                                                           : sim_rules::RuleLimits::Classic1to1();
        const sim_rules::RuleEngine rule_engine{s_host.rules, limits};
        const i64 next =
            rule_engine.ApplyRulePipeline(StrID{pipeline}, current, hook->api, std::span{params.data(), param_count});
        current = ClampToRange(*hook, arg_span, next, current);
    }

    if (s_host.luau != nullptr) {
        const auto [next, handled] = s_host.luau->InvokeGameHook(hook->api, static_cast<f64>(current));
        if (handled && std::isfinite(next)) {
            current = ClampToRange(*hook, arg_span, static_cast<i64>(std::llround(next)), current);
        }
    }

    return current;
}

i32 DispatchModEvent(i32 id, std::va_list context) noexcept {
    if (!s_host.policy.mod_hooks || s_host.luau == nullptr) return 0;
    const ModHook* hook = FindModHook(id);
    if (hook == nullptr || hook->kind != MOD_HOOK_EVENT || hook->api == nullptr) return 0;

    std::array<i64, MOD_HOOK_MAX_ARGS> args{};
    u8 argc = 0u;
    if (!UnpackModHookArgs(*hook, context, args, &argc)) return 0;

    std::array<std::pair<StrView, sim::LuauScalar>, MOD_HOOK_MAX_ARGS> fields{};
    usize field_count = 0u;
    for (usize i = 0u; i < argc; ++i) {
        if (hook->args[i] != nullptr) {
            fields[field_count++] = {StrView{hook->args[i]}, static_cast<f64>(args[i])};
        }
    }
    s_host.luau->DispatchEvent(StrID{hook->api}, std::span{fields.data(), field_count});

    const auto [ret, handled] = s_host.luau->InvokeGameHook(hook->api, 0.0);
    if (hook->cancel != 0u && handled && ret != 0.0) return 1;
    return 0;
}

i64 DispatchModCap(StrView key, i64 default_value) noexcept {
    if (!s_host.policy.extended_limits && !s_host.policy.mod_hooks) return default_value;
    i64 current =
        s_host.policy.extended_limits ? ActiveExtendedState().ResolveLimit(key, default_value, false) : default_value;
    if (!s_host.policy.mod_hooks) return current;
    if (s_host.rules != nullptr) {
        StrView pipe{};
        if (key == "hp") pipe = "bof3.stat_clamp_hp";
        if (key == "stat") pipe = "bof3.stat_clamp_pwr";
        if (key == "stack") pipe = "bof3.stack_limit";
        if (key == "zenny") pipe = "bof3.zenny_limit";
        if (key == "party") pipe = "bof3.party_limit";
        if (!pipe.empty()) {
            const sim_rules::RuleLimits limits = s_host.policy.extended_limits ? sim_rules::RuleLimits::UnlockedModern()
                                                                               : sim_rules::RuleLimits::Classic1to1();
            const sim_rules::RuleEngine rule_engine{s_host.rules, limits};
            const i64 next = rule_engine.ApplyRulePipeline(StrID{pipe}, current, key);
            if (next > 0) current = next;
        }
    }
    if (s_host.luau != nullptr) {
        const Str hook_name = std::format("limit.{}", key);
        const auto [next, handled] = s_host.luau->InvokeGameHook(hook_name, static_cast<f64>(current));
        if (handled && std::isfinite(next) && next > 0.0) {
            current = static_cast<i64>(std::llround(next));
        }
    }
    return current;
}

void RegisterBof3GameLuauApi(sim::LuauHost& luau) {
    luau.RegisterHostFunction(
        "bof3_game", "get_limit",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            const Str key = ScalarToString(args, 0u);
            const i64 fallback = static_cast<i64>(std::llround(ScalarToNumber(args, 1u, 0.0)));
            return std::vector<sim::LuauScalar>{static_cast<f64>(DispatchModCap(key, fallback))};
        });

    luau.RegisterHostFunction(
        "bof3_game", "set_limit",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().extended_limits) return std::vector<sim::LuauScalar>{false};
            const Str key = ScalarToString(args, 0u);
            const i64 val = static_cast<i64>(std::llround(ScalarToNumber(args, 1u, 0.0)));
            if (key.empty() || val <= 0) return std::vector<sim::LuauScalar>{false};
            auto& lim = ActiveExtendedState().Limits();
            if (key == "party") {
                lim.max_party = std::max<i64>(val, 1);
            } else if (key == "damage") {
                lim.max_damage = val;
            } else if (key == "hp") {
                lim.max_hp = val;
            } else if (key == "ap") {
                lim.max_ap = val;
            } else if (key == "stat") {
                lim.max_stat = val;
            } else if (key == "level") {
                lim.max_level = val;
            } else if (key == "stack") {
                lim.max_stack = val;
            } else if (key == "zenny") {
                lim.max_zenny = val;
            } else if (key == "exp") {
                lim.max_exp = val;
            } else if (key == "gear_slots") {
                lim.max_gear_slots = std::max<i64>(val, 1);
            } else {
                HookSystem::Caps::Set(key, val);
                return std::vector<sim::LuauScalar>{true};
            }
            HookSystem::Caps::Set(key, val);
            return std::vector<sim::LuauScalar>{true};
        });

    luau.RegisterHostFunction(
        "bof3_game", "set_enemy_scale",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().mod_hooks) return std::vector<sim::LuauScalar>{false};
            const i32 enemy_id = static_cast<i32>(std::llround(ScalarToNumber(args, 0u, -1.0)));
            EnemyScaleSpec spec{};
            spec.hp.mult = ScalarToNumber(args, 1u, 1.0);
            spec.power.mult = ScalarToNumber(args, 2u, 1.0);
            spec.defense.mult = ScalarToNumber(args, 3u, 1.0);
            spec.exp_mult = ScalarToNumber(args, 4u, 1.0);
            spec.zenny_mult = ScalarToNumber(args, 5u, 1.0);
            if (enemy_id < 0) {
                ActiveExtendedState().SetGlobalEnemyScale(spec);
            } else {
                ActiveExtendedState().SetEnemyScale(static_cast<u32>(enemy_id), spec);
            }
            return std::vector<sim::LuauScalar>{true};
        });

    luau.RegisterHostFunction(
        "bof3_game", "queue_enemy_spawn",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().mod_hooks) return std::vector<sim::LuauScalar>{0.0};
            EnemySpawnRequest req{};
            req.enemy_id = static_cast<u32>(std::max<i64>(0, static_cast<i64>(std::llround(ScalarToNumber(args, 0u)))));
            req.slot = static_cast<i32>(std::llround(ScalarToNumber(args, 1u, -1.0)));
            req.x = static_cast<i32>(std::llround(ScalarToNumber(args, 2u, 0.0)));
            req.y = static_cast<i32>(std::llround(ScalarToNumber(args, 3u, 0.0)));
            ActiveExtendedState().QueueEnemySpawn(req);
            return std::vector<sim::LuauScalar>{static_cast<f64>(ActiveExtendedState().PendingSpawns().size())};
        });

    luau.RegisterHostFunction(
        "bof3_game", "clear_enemy_scales",
        [](StrView, std::span<const sim::LuauScalar>) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            ActiveExtendedState().ClearAllEnemyScales();
            return std::vector<sim::LuauScalar>{true};
        });

    luau.RegisterHostFunction(
        "bof3_game", "hook_count",
        [](StrView, std::span<const sim::LuauScalar>) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            return std::vector<sim::LuauScalar>{static_cast<f64>(kModHooks.size())};
        });

    ENGINE_LOG_CH_INFO(::core::LogChannel::Mods, std::format("bof3_game Luau API bound ({} decomp hooks, {} caps)",
                                                             kModHooks.size(), kModCaps.size()));
}

} // namespace bof3::bridge
