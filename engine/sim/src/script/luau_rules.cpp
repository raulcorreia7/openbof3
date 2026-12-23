#include <engine/base/log.hpp>

#include "luau_callbacks_internal.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace sim {
namespace {

using Host = LuauHost::Impl;

RuleStage CheckedStage(lua_State* state) {
    const auto name = CheckedName(state, 3);
    if (name == "before") return RuleStage::Before;
    if (name == "resolve") return RuleStage::Resolve;
    if (name == "after") return RuleStage::After;
    luaL_error(state, "rules.add stage must be 'before', 'resolve', or 'after'");
}

int RulesParam(lua_State* state) {
    const auto name = CheckedName(state, 1);
    if (const auto* ctx = GetHost(state)->active_rule) {
        for (const auto& [key, value] : ctx->params) {
            if (key != name) continue;
            lua_pushnumber(state, value);
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int RulesTag(lua_State* state) {
    if (const auto* ctx = GetHost(state)->active_rule)
        lua_pushlstring(state, ctx->tag.data(), ctx->tag.size());
    else
        lua_pushnil(state);
    return 1;
}

void Quarantine(Host& host, Host::RuleState& rule, StrView reason) noexcept {
    rule.quarantined = true;
    try {
        Str message = "Luau rule failure in mod '" + rule.mod_id + "' rule '" + rule.rule_name + "' (pipeline '" +
                      rule.pipeline_name + "'): ";
        message += reason;
        ENGINE_LOG_CH_WARN(core::LogChannel::Mods, message);
        host.rule_errors.push_back(LuauError{std::move(message)});
    } catch (...) {
        // Leave the rule quarantined even if the diagnostic could not be allocated.
        return;
    }
}

Str RuleError(lua_State* state) {
    if (lua_type(state, -1) != LUA_TSTRING) return "runtime error: non-string value";
    usize length{};
    const auto* text = lua_tolstring(state, -1, &length);
    return Str("runtime error: ").append(text, length);
}

Opt<Str> ApplyRuleResult(lua_State* state, LuauRuleContext& ctx, bool& cancelled) {
    const int value_type = lua_type(state, -2);
    const int cancel_type = lua_type(state, -1);
    if (value_type != LUA_TNUMBER && value_type != LUA_TNIL) {
        return Str("Luau rule value must be a finite number or nil, got ") + lua_typename(state, value_type);
    }
    if (cancel_type != LUA_TBOOLEAN && cancel_type != LUA_TNIL) {
        return Str("Luau rule cancelled result must be boolean or nil, got ") + lua_typename(state, cancel_type);
    }
    if (value_type == LUA_TNUMBER) {
        const f64 value = lua_tonumber(state, -2);
        if (!std::isfinite(value)) return "Luau rule returned a non-finite value";
        ctx.value = value;
    }
    if (cancel_type == LUA_TBOOLEAN) cancelled = lua_toboolean(state, -1) != 0;
    return {};
}

void RunRule(Host& host, Host::RuleState& rule, int ref, LuauRuleContext& ctx, bool& cancelled) {
    auto* state = host.l;
    const int base = lua_gettop(state);
    try {
        lua_getref(state, ref);
        lua_pushnumber(state, ctx.value);
        lua_pushboolean(state, cancelled);
        if (host.CallLuaRef(rule.mod_id, ref, 2, 2, &ctx) != 0) {
            Quarantine(host, rule, RuleError(state));
        } else if (auto error = ApplyRuleResult(state, ctx, cancelled)) {
            Quarantine(host, rule, *error);
        }
    } catch (...) {
        Quarantine(host, rule, "Luau rule callback raised a C++ exception");
    }
    lua_settop(state, base);
}

int RulesAdd(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "rules.add");
    const auto pipeline = CheckedName(state, 1);
    const auto name = CheckedName(state, 2);
    const auto stage = CheckedStage(state);
    const auto priority = luau_callbacks_detail::CheckedPriority(state, 4);
    constexpr int kRuleCallbackArgIndex = 5;
    luaL_checktype(state, kRuleCallbackArgIndex, LUA_TFUNCTION);
    const StrID pipe_id{pipeline};
    const StrID id{name};
    const StrID owner{host.current_mod_id};
    auto& registry = host.world.Rules();
    if (!registry.Accepts<LuauRuleContext>(pipe_id)) luaL_error(state, "rules.add pipeline context type mismatch");
    const int ref = lua_ref(state, 5);
    auto rule = std::make_shared<Host::RuleState>(Str(host.current_mod_id), Str(pipeline), Str(name));
    auto callback = [&host, alive = host.alive_token, rule = std::move(rule), ref](LuauRuleContext& ctx,
                                                                                   bool& cancelled) {
        if (rule->quarantined || !alive->load(std::memory_order_acquire)) return;
        RunRule(host, *rule, ref, ctx, cancelled);
    };
    if (!host.pending) registry.GetOrCreate<LuauRuleContext>(pipe_id).AddRule(owner, id, stage, priority, callback);
    auto& list = host.EnsureModRuntime(host.current_mod_id).registered_rules;
    const auto it =
        std::ranges::find_if(list, [&](const Host::SavedRule& r) { return r.pipe_id == pipe_id && r.rule_id == id; });
    Host::SavedRule entry{owner, pipe_id, id, stage, priority, std::move(callback), ref};
    if (it == list.end())
        list.push_back(std::move(entry));
    else {
        lua_unref(state, it->fn_ref);
        *it = std::move(entry);
    }
    return 0;
}

int RulesRemove(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "rules.remove");
    const auto pipeline = CheckedName(state, 1);
    const auto name = CheckedName(state, 2);
    const StrID pipe_id{pipeline};
    const StrID rule_id{name};
    const StrID owner{host.current_mod_id};
    auto& list = host.EnsureModRuntime(host.current_mod_id).registered_rules;
    const auto it = std::ranges::find_if(
        list, [&](const Host::SavedRule& r) { return r.pipe_id == pipe_id && r.rule_id == rule_id; });
    if (it == list.end()) {
        lua_pushboolean(state, 0);
        return 1;
    }
    if (!host.pending) {
        if (auto* pipe = host.world.Rules().find<LuauRuleContext>(pipe_id)) {
            (void)pipe->DetachRule(owner, rule_id);
        }
    }
    lua_unref(state, it->fn_ref);
    list.erase(it);
    lua_pushboolean(state, 1);
    return 1;
}

bool ReadRuleParams(lua_State* state, int index, std::vector<std::pair<Str, f64>>& out) {
    out.clear();
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING || lua_type(state, -1) != LUA_TNUMBER) {
            lua_pop(state, 2);
            return false;
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(state, -2, &klen);
        const f64 num = lua_tonumber(state, -1);
        if (klen == 0 || StrView{kraw, klen}.contains('\0') || !std::isfinite(num)) {
            lua_pop(state, 2);
            return false;
        }
        out.emplace_back(Str{kraw, klen}, num);
        lua_pop(state, 1);
    }
    return true;
}

int RulesExecute(lua_State* state) {
    auto& host = *GetHost(state);
    const auto pipeline = CheckedName(state, 1);
    f64 initial_value = 0.0;
    if (!ReadNumber(state, 2, initial_value)) luaL_error(state, "rules.execute value must be a finite number");
    constexpr int kTagArgIdx = 3;
    constexpr int kParamsArgIdx = 4;
    StrView tag{};
    if (!lua_isnoneornil(state, kTagArgIdx)) {
        luaL_checktype(state, kTagArgIdx, LUA_TSTRING);
        usize tlen = 0;
        const char* traw = lua_tolstring(state, kTagArgIdx, &tlen);
        tag = StrView{traw, tlen};
    }
    host.pending_rule_params.clear();
    if (!lua_isnoneornil(state, kParamsArgIdx)) {
        luaL_checktype(state, kParamsArgIdx, LUA_TTABLE);
        if (!ReadRuleParams(state, kParamsArgIdx, host.pending_rule_params)) {
            host.pending_rule_params.clear();
            luaL_error(state, "rules.execute params must map non-empty strings to finite numbers");
        }
    }
    const StrID pipe_id{pipeline};
    auto& registry = host.world.Rules();
    if (!registry.Accepts<LuauRuleContext>(pipe_id)) {
        host.pending_rule_params.clear();
        luaL_error(state, "rules.execute pipeline context type mismatch");
    }
    auto& pipe = registry.GetOrCreate<LuauRuleContext>(pipe_id);
    if (pipe.Dispatching()) {
        host.pending_rule_params.clear();
        luaL_error(state, "rules.execute cannot re-enter a dispatching pipeline");
    }
    LuauRuleContext ctx{initial_value, Str(tag), {}};
    for (auto& [k, v] : host.pending_rule_params) {
        ctx.params.insert_or_assign(std::move(k), v);
    }
    host.pending_rule_params.clear();
    const bool completed = pipe.Execute(ctx);
    lua_pushnumber(state, ctx.value);
    lua_pushboolean(state, completed ? 0 : 1);
    return 2;
}

} // namespace

namespace luau_callbacks_detail {

void RegisterLuauRules(lua_State* state, Host* host) {
    PushLibTable(state, host, "rules",
                 {{"add", &RulesAdd},
                  {"remove", &RulesRemove},
                  {"execute", &RulesExecute},
                  {"param", &RulesParam},
                  {"tag", &RulesTag}});
}

} // namespace luau_callbacks_detail

} // namespace sim
