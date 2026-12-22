#include <engine/base/log.hpp>

#include "luau_callbacks_internal.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace sim {
namespace {

using Host = LuauHost::Impl;

RuleStage checked_stage(lua_State* state) {
    const auto name = checked_name(state, 3);
    if (name == "before") return RuleStage::Before;
    if (name == "resolve") return RuleStage::Resolve;
    if (name == "after") return RuleStage::After;
    luaL_error(state, "rules.add stage must be 'before', 'resolve', or 'after'");
}

int rules_param(lua_State* state) {
    const auto name = checked_name(state, 1);
    if (const auto* ctx = get_host(state)->active_rule) {
        for (const auto& [key, value] : ctx->params) {
            if (key != name) continue;
            lua_pushnumber(state, value);
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int rules_tag(lua_State* state) {
    if (const auto* ctx = get_host(state)->active_rule)
        lua_pushlstring(state, ctx->tag.data(), ctx->tag.size());
    else
        lua_pushnil(state);
    return 1;
}

void quarantine(Host& host, Host::RuleState& rule, StrView reason) noexcept {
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

Str rule_error(lua_State* state) {
    if (lua_type(state, -1) != LUA_TSTRING) return "runtime error: non-string value";
    usize length{};
    const auto* text = lua_tolstring(state, -1, &length);
    return Str("runtime error: ").append(text, length);
}

Opt<Str> apply_rule_result(lua_State* state, LuauRuleContext& ctx, bool& cancelled) {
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

void run_rule(Host& host, Host::RuleState& rule, int ref, LuauRuleContext& ctx, bool& cancelled) {
    auto* state = host.L;
    const int base = lua_gettop(state);
    try {
        lua_getref(state, ref);
        lua_pushnumber(state, ctx.value);
        lua_pushboolean(state, cancelled);
        if (host.call_lua_ref(rule.mod_id, ref, 2, 2, &ctx) != 0) {
            quarantine(host, rule, rule_error(state));
        } else if (auto error = apply_rule_result(state, ctx, cancelled)) {
            quarantine(host, rule, *error);
        }
    } catch (...) {
        quarantine(host, rule, "Luau rule callback raised a C++ exception");
    }
    lua_settop(state, base);
}

int rules_add(lua_State* state) {
    auto& host = luau_callbacks_detail::registration_host(state, "rules.add");
    const auto pipeline = checked_name(state, 1);
    const auto name = checked_name(state, 2);
    const auto stage = checked_stage(state);
    const auto priority = luau_callbacks_detail::checked_priority(state, 4);
    luaL_checktype(state, 5, LUA_TFUNCTION);
    const StrID pipe_id{pipeline};
    const StrID id{name};
    const StrID owner{host.current_mod_id};
    auto& registry = host.world.rules();
    if (!registry.accepts<LuauRuleContext>(pipe_id)) luaL_error(state, "rules.add pipeline context type mismatch");
    const int ref = lua_ref(state, 5);
    auto rule = std::make_shared<Host::RuleState>(Str(host.current_mod_id), Str(pipeline), Str(name));
    auto callback = [&host, alive = host.alive_token, rule = std::move(rule), ref](LuauRuleContext& ctx,
                                                                                   bool& cancelled) {
        if (rule->quarantined || !alive->load(std::memory_order_acquire)) return;
        run_rule(host, *rule, ref, ctx, cancelled);
    };
    if (!host.pending) registry.get_or_create<LuauRuleContext>(pipe_id).add_rule(owner, id, stage, priority, callback);
    auto& list = host.mod_runtime(host.current_mod_id).registered_rules;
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

} // namespace

namespace luau_callbacks_detail {

void register_luau_rules(lua_State* state, Host* host) {
    push_lib_table(state, host, "rules", {{"add", &rules_add}, {"param", &rules_param}, {"tag", &rules_tag}});
}

} // namespace luau_callbacks_detail

} // namespace sim
