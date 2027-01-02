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
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <utility>
#include <vector>

extern "C" {
#include "game/character.h"
#include "game/gene.h"
#include "menu/save_data.h"
#include "scenario/party.h"
#include "slus/data.h"
}

namespace bof3::bridge {
namespace {

using ::core::f64;
using ::core::Opt;
using ::core::Str;
using ::core::StrID;
using ::core::u32;

constexpr u32 kMasterIdCount = static_cast<u32>(MASTER_MERYLEEP) + 1u;
constexpr i64 kVanillaZennyCap = 999999;
constexpr StrView kLimitPrefix = "limit.";

[[nodiscard]] StrView LimitPipeline(StrView key) noexcept {
    if (key == "damage") return "bof3.damage_limit";
    if (key == "hp") return "bof3.stat_clamp_hp";
    if (key == "ap") return "bof3.stat_clamp_ap";
    if (key == "stat") return "bof3.stat_clamp_pwr";
    if (key == "level") return "bof3.stat_clamp_level";
    if (key == "gear_slots") return "bof3.gear_slot_limit";
    if (key == "item" || key == "stack") return "bof3.stack_limit";
    if (key == "zenny") return "bof3.zenny_limit";
    if (key == "party") return "bof3.party_limit";
    return {};
}

[[nodiscard]] bool EqualsIgnoreCase(StrView a, StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0u; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

[[nodiscard]] Opt<u32> ParseBoundedIndex(StrView text, StrView prefix, u32 limit) noexcept {
    if (text.size() > prefix.size() && EqualsIgnoreCase(text.substr(0u, prefix.size()), prefix)) {
        text.remove_prefix(prefix.size());
    }
    if (text.empty()) return std::nullopt;
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
    if (ec != std::errc{} || ptr != text.data() + text.size() || val >= limit) return std::nullopt;
    return val;
}

[[nodiscard]] Opt<u32> ResolveGeneId(StrView id) noexcept {
    static constexpr std::array<StrView, GENE_ID_COUNT> kGeneNames{{
        "flame",
        "frost",
        "thunder",
        "shadow",
        "radiance",
        "force",
        "defender",
        "eldritch",
        "miracle",
        "gross",
        "thorn",
        "reverse",
        "mutant",
        "unknown",
        "trance",
        "failure",
        "fusion",
        "infinity",
    }};
    for (u32 i = 0u; i < kGeneNames.size(); ++i) {
        if (EqualsIgnoreCase(id, kGeneNames[i])) return i;
    }
    return ParseBoundedIndex(id, "gene_", GENE_ID_COUNT);
}

[[nodiscard]] Opt<u32> ResolveMasterId(StrView id) noexcept {
    static constexpr std::array<StrView, kMasterIdCount> kMasterNames{{
        "bunyan",
        "mygas",
        "yggdrasil",
        "dlonzo",
        "fahl",
        "durandal",
        "giotto",
        "hondara",
        "emitai",
        "deis",
        "hachio",
        "bais",
        "lang",
        "lee",
        "wynn",
        "ladon",
        "meryleep",
    }};
    for (u32 i = 0u; i < kMasterNames.size(); ++i) {
        if (EqualsIgnoreCase(id, kMasterNames[i])) return i;
    }
    return ParseBoundedIndex(id, "master_", kMasterIdCount);
}

[[nodiscard]] Opt<usize> ResolveCharacterSlot(std::span<const sim::LuauScalar> args, usize index) noexcept {
    if (index >= args.size() || std::holds_alternative<std::monostate>(args[index])) {
        const u8 leader_id = g_SaveData.party.order[PARTY_ORDER_FIELD][0];
        if (leader_id < CHAR_ID_SLOT_COUNT && g_CharSlot[leader_id] < CHAR_INDEX_COUNT) {
            return static_cast<usize>(g_CharSlot[leader_id]);
        }
        return static_cast<usize>(CHAR_INDEX_RYU);
    }
    const auto* n = std::get_if<f64>(&args[index]);
    if (n == nullptr || !std::isfinite(*n) || *n < 0.0) return std::nullopt;
    const i64 raw = static_cast<i64>(std::llround(*n));
    if (raw >= 0 && raw < CHAR_INDEX_COUNT) return static_cast<usize>(raw);
    if (raw >= 0 && raw < CHAR_ID_SLOT_COUNT && g_CharSlot[raw] < CHAR_INDEX_COUNT) {
        return static_cast<usize>(g_CharSlot[raw]);
    }
    return std::nullopt;
}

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

[[nodiscard]] sim_rules::RuleEngine ActiveRuleEngine() noexcept {
    const auto limits = HookSystem::Policy().extended_limits ? sim_rules::RuleLimits::UnlockedModern()
                                                             : sim_rules::RuleLimits::Classic1to1();
    return sim_rules::RuleEngine{s_host.rules, limits};
}

[[nodiscard]] i64 ApplyGameHook(StrView api, i64 current) noexcept {
    if (s_host.luau == nullptr) return current;
    const auto [next, handled] = s_host.luau->InvokeGameHook(api, static_cast<f64>(current));
    if (!handled || !std::isfinite(next) || next < static_cast<f64>(std::numeric_limits<i64>::min()) ||
        next >= -static_cast<f64>(std::numeric_limits<i64>::min()))
        return current;
    return static_cast<i64>(std::llround(next));
}

[[nodiscard]] i64 ApplyValueRule(const ModHook& hook, std::span<const i64> args, i64 value) noexcept {
    if (s_host.rules == nullptr) return value;
    const StrView pipeline = RulePipelineForHookApi(hook.api);
    if (pipeline.empty()) return value;
    std::array<std::pair<StrView, f64>, MOD_HOOK_MAX_ARGS> params{};
    usize count = 0u;
    for (usize i = 0u; i < args.size(); ++i) {
        if (hook.args[i] != nullptr) params[count++] = {StrView{hook.args[i]}, static_cast<f64>(args[i])};
    }
    const i64 next =
        ActiveRuleEngine().ApplyRulePipeline(StrID{pipeline}, value, hook.api, std::span{params.data(), count});
    return ClampToRange(hook, args, next, value);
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
    if (api.starts_with(kLimitPrefix)) return LimitPipeline(api.substr(kLimitPrefix.size()));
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

    // Each decomp limit site wraps HOOK_CAP in HOOK_VALUE. Only limit.item has a distinct callback after limit.stack.
    const StrView api = hook->api;
    if (api.starts_with(kLimitPrefix)) return api == "limit.item" ? ApplyGameHook(api, value) : value;

    std::array<i64, MOD_HOOK_MAX_ARGS> args{};
    u8 argc = 0u;
    if (!UnpackModHookArgs(*hook, context, args, &argc)) return value;
    const std::span<const i64> arg_span{args.data(), argc};

    const i64 current = ApplyValueRule(*hook, arg_span, value);
    return ClampToRange(*hook, arg_span, ApplyGameHook(api, current), current);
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
    i64 current = HookSystem::Caps::Get(key, default_value);
    if (!HookSystem::Policy().mod_hooks || key.empty()) return current;
    if (s_host.rules != nullptr) {
        const StrView pipe = LimitPipeline(key);
        if (!pipe.empty()) {
            const i64 next = ActiveRuleEngine().ApplyRulePipeline(StrID{pipe}, current, key);
            if (next > 0) current = next;
        }
    }
    if (s_host.luau == nullptr) return current;
    try {
        Str api{kLimitPrefix};
        api.append(key);
        const i64 next = ApplyGameHook(api, current);
        return next > 0 ? next : current;
    } catch (const std::exception& error) {
        ENGINE_LOG_CH_WARN(::core::LogChannel::Mods, error.what());
        return current;
    }
}

void RegisterBof3GameLuauApi(sim::LuauHost& luau) {
    luau.RegisterHostFunction(
        "bof3_game", "zenny",
        [](StrView, std::span<const sim::LuauScalar>) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            return std::vector<sim::LuauScalar>{static_cast<f64>(g_SaveData.zenny)};
        });

    luau.RegisterHostFunction(
        "bof3_game", "add_zenny",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().mod_hooks) {
                return std::vector<sim::LuauScalar>{static_cast<f64>(g_SaveData.zenny)};
            }
            const i64 delta = static_cast<i64>(std::llround(ScalarToNumber(args, 0u, 0.0)));
            const i64 max_u32 = static_cast<i64>(std::numeric_limits<u32>::max());
            const i64 cap = std::clamp<i64>(DispatchModCap("zenny", kVanillaZennyCap), 0, max_u32);
            const i64 current = static_cast<i64>(g_SaveData.zenny);
            const i64 next = std::clamp<i64>(current + delta, 0, cap);
            if (next > current) {
                const i64 earned = static_cast<i64>(g_SaveData.total_zenny_earned) + (next - current);
                g_SaveData.total_zenny_earned = static_cast<u32>(std::min<i64>(earned, max_u32));
            }
            g_SaveData.zenny = static_cast<u32>(next);
            return std::vector<sim::LuauScalar>{static_cast<f64>(g_SaveData.zenny)};
        });

    luau.RegisterHostFunction(
        "bof3_game", "unlock_gene",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().mod_hooks) return std::vector<sim::LuauScalar>{false};
            const Str gene_id = ScalarToString(args, 0u);
            const Opt<u32> idx = ResolveGeneId(gene_id);
            if (!idx.has_value()) return std::vector<sim::LuauScalar>{false};
            if (!ResolveCharacterSlot(args, 1u).has_value()) return std::vector<sim::LuauScalar>{false};
            g_SaveData.found_genes |= (1u << *idx);
            return std::vector<sim::LuauScalar>{true};
        });

    luau.RegisterHostFunction(
        "bof3_game", "enroll_master",
        [](StrView, std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            if (!HookSystem::Policy().mod_hooks) return std::vector<sim::LuauScalar>{false};
            const Str master_id = ScalarToString(args, 0u);
            const Opt<u32> idx = ResolveMasterId(master_id);
            const Opt<usize> slot = ResolveCharacterSlot(args, 1u);
            if (!idx.has_value() || !slot.has_value()) return std::vector<sim::LuauScalar>{false};
            const auto byte_idx = static_cast<usize>(*idx >> 3u);
            const u8 bit = static_cast<u8>(1u << (*idx & 7u));
            if (byte_idx < MASTER_FLAG_BYTES) {
                g_SaveData.masters_met[byte_idx] |= bit;
                g_SaveData.masters_apprenticed[byte_idx] |= bit;
            }
            Character& chr = g_SaveData.characters[*slot];
            chr.master_id = static_cast<u8>(*idx);
            chr.master_level = chr.level;
            return std::vector<sim::LuauScalar>{true};
        });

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
            const std::array multipliers{&spec.hp.mult, &spec.power.mult, &spec.defense.mult, &spec.exp_mult,
                                         &spec.zenny_mult};
            for (usize i = 0; i < multipliers.size(); ++i) {
                *multipliers[i] = ScalarToNumber(args, i + 1u, 1.0);
            }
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
            constexpr usize kSpawnX = 2u;
            constexpr usize kSpawnY = 3u;
            EnemySpawnRequest req{};
            req.enemy_id = static_cast<u32>(std::max<i64>(0, static_cast<i64>(std::llround(ScalarToNumber(args, 0u)))));
            req.slot = static_cast<i32>(std::llround(ScalarToNumber(args, 1u, -1.0)));
            req.x = static_cast<i32>(std::llround(ScalarToNumber(args, kSpawnX, 0.0)));
            req.y = static_cast<i32>(std::llround(ScalarToNumber(args, kSpawnY, 0.0)));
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
