#include <engine/core/log.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace engine::sim {
namespace {

using Host = LuauHost::Impl;
using Runtime = Host::ModRuntime;

Host& registration_host(lua_State* state, cstr api) {
    auto& host = *get_host(state);
    if (host.current_mod_id.empty()) luaL_error(state, "%s requires an active mod", api);
    if (host.callbacks_live()) luaL_error(state, "%s is not allowed during callback dispatch", api);
    return host;
}

// Luau argument errors can skip destructors. Validate before taking ownership.
StrView checked_name(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    usize size{};
    const auto* data = lua_tolstring(state, index, &size);
    const StrView name{data, size};
    if (name.empty() || name.contains('\0')) luaL_error(state, "Expected a non-empty name without null characters");
    return name;
}

i32 checked_priority(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TNUMBER);
    const f64 n = lua_tonumber(state, index);
    if (!std::isfinite(n) || std::trunc(n) != n || n < std::numeric_limits<i32>::min() ||
        n > std::numeric_limits<i32>::max()) {
        luaL_error(state, "Priority must be a finite 32-bit integer");
    }
    return static_cast<i32>(n);
}

SimPhase checked_phase(lua_State* state) {
    const auto name = checked_name(state, 1);
    if (name == "PreSim") return SimPhase::PreSim;
    if (name == "Input") return SimPhase::Input;
    if (name == "Sim") return SimPhase::Sim;
    if (name == "Rules") return SimPhase::Rules;
    if (name == "Physics") return SimPhase::Physics;
    if (name == "PostSim") return SimPhase::PostSim;
    if (name == "RenderPrep") return SimPhase::RenderPrep;
    luaL_error(state, "Unknown system phase");
}

RuleStage checked_stage(lua_State* state) {
    const auto name = checked_name(state, 3);
    if (name == "before") return RuleStage::Before;
    if (name == "resolve") return RuleStage::Resolve;
    if (name == "after") return RuleStage::After;
    luaL_error(state, "rules.add stage must be 'before', 'resolve', or 'after'");
}

void call_one(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_getref(host.L, fn_ref);
    lua_pushnumber(host.L, value);
    if (host.call_lua_ref(mod, fn_ref, 1, 0) != 0) lua_pop(host.L, 1);
}

int events_subscribe(lua_State* state) {
    auto& host = registration_host(state, "events.subscribe");
    const StrId id{checked_name(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    if (!host.event_bridge.active()) {
        host.event_bridge = host.world.event_bus().subscribe<LuauNamedEvent>([&host](const LuauNamedEvent& event) {
            const auto it = host.event_handlers.find(event.name);
            if (it == host.event_handlers.end()) return;
            for (const auto& handler : it->second) call_one(host, handler.mod_id, handler.fn_ref, event.payload);
        });
    }
    const int ref = lua_ref(state, 2);
    auto& rt = host.mod_runtime(host.current_mod_id);
    host.add_event_handler(id, {Str(host.current_mod_id), ref, host.system_order_for(rt), rt.registered_events.size()});
    rt.registered_events.emplace_back(id, ref);
    return 0;
}

int events_emit(lua_State* state) {
    auto& host = *get_host(state);
    const StrId id{checked_name(state, 1)};
    const f64 payload = luaL_optnumber(state, 2, 0.0);
    if (host.pending)
        host.pending->events.push_back({id, payload});
    else
        host.world.event_bus().emit<LuauNamedEvent>(id, payload);
    return 0;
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
    auto& host = registration_host(state, "rules.add");
    const auto pipeline = checked_name(state, 1);
    const auto name = checked_name(state, 2);
    const auto stage = checked_stage(state);
    const auto priority = checked_priority(state, 4);
    luaL_checktype(state, 5, LUA_TFUNCTION);
    const StrId pipe_id{pipeline};
    const StrId id{name};
    const StrId owner{host.current_mod_id};
    auto& registry = host.world.rules();
    const bool created = host.pending && !registry.find<LuauRuleContext>(pipe_id);
    auto* pipe = registry.try_get_or_create<LuauRuleContext>(pipe_id);
    if (!pipe) luaL_error(state, "rules.add pipeline context type mismatch");

    if (created) host.pending->pipelines.push_back(pipe_id);
    const int ref = lua_ref(state, 5);
    auto rule = std::make_shared<Host::RuleState>(Str(host.current_mod_id), Str(pipeline), Str(name));
    auto callback = [&host, alive = host.alive_token, rule = std::move(rule), ref](LuauRuleContext& ctx,
                                                                                   bool& cancelled) {
        if (rule->quarantined || !alive->load(std::memory_order_acquire)) return;
        run_rule(host, *rule, ref, ctx, cancelled);
    };
    pipe->add_rule(owner, id, stage, priority, callback);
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

SystemFn make_system(Host& host, int ref) {
    return [&host, alive = host.alive_token, mod = Str(host.current_mod_id), ref](entt::registry&, f64 dt) {
        if (alive->load(std::memory_order_acquire)) call_one(host, mod, ref, dt);
    };
}

bool apply_override(Host& host, Runtime& rt, StrId id, bool enabled, int ref = LUA_NOREF) {
    auto& layers = rt.system_overrides;
    const auto it = std::ranges::find(layers, id, &Host::SavedSystemOverride::id);
    Host::SavedSystemOverride update{id, {}, enabled, ref};
    if (ref != LUA_NOREF)
        update.replacement = make_system(host, ref);
    else if (it != layers.end()) {
        update.replacement = it->replacement;
        update.fn_ref = it->fn_ref;
    }
    const StrId owner{host.current_mod_id};
    if (!host.world.scheduler().set_override(id, owner, host.system_order_for(rt), update.replacement, enabled)) {
        return false;
    }
    if (it == layers.end())
        layers.push_back(std::move(update));
    else {
        if (ref != LUA_NOREF) lua_unref(host.L, it->fn_ref);
        *it = std::move(update);
    }
    return true;
}

int registration_result(lua_State* state, bool ok, int ref = LUA_NOREF) {
    if (!ok) lua_unref(state, ref);
    lua_pushboolean(state, ok);
    return 1;
}

template <bool Enabled> int systems_enable(lua_State* state) {
    auto& host = registration_host(state, Enabled ? "systems.enable" : "systems.disable");
    const StrId id{checked_name(state, 1)};
    return registration_result(state, apply_override(host, host.mod_runtime(host.current_mod_id), id, Enabled));
}

int systems_replace(lua_State* state) {
    auto& host = registration_host(state, "systems.replace");
    const StrId id{checked_name(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    return registration_result(state, apply_override(host, host.mod_runtime(host.current_mod_id), id, true, ref), ref);
}

bool register_system(Host& host, SimPhase phase, StrId id, i32 priority, int ref) {
    auto& rt = host.mod_runtime(host.current_mod_id);
    auto& scheduler = host.world.scheduler();
    const auto own = std::ranges::find(rt.registered_systems, id, &Host::SavedSystem::id);
    if (own == rt.registered_systems.end()) {
        auto fn = make_system(host, ref);
        if (!scheduler.try_register_system(phase, id, fn, priority)) return false;
        host.system_order_for(rt);
        rt.registered_systems.push_back({phase, id, priority, std::move(fn), ref});
        return true;
    }
    if (own->phase != phase || !scheduler.set_priority(id, priority)) return false;
    if (!apply_override(host, rt, id, true, ref)) {
        (void)scheduler.set_priority(id, own->priority);
        return false;
    }
    own->priority = priority;
    return true;
}

int systems_register(lua_State* state) {
    auto& host = registration_host(state, "systems.register");
    const auto phase = checked_phase(state);
    const StrId id{checked_name(state, 2)};
    luaL_checktype(state, 3, LUA_TFUNCTION);
    const i32 priority = lua_isnoneornil(state, 4) ? 0 : checked_priority(state, 4);
    const int ref = lua_ref(state, 3);
    return registration_result(state, register_system(host, phase, id, priority, ref), ref);
}

} // namespace

void register_luau_callbacks(lua_State* state, LuauHost::Impl* host) {
    push_lib_table(state, host, "events", {{"subscribe", &events_subscribe}, {"emit", &events_emit}});
    push_lib_table(state, host, "rules", {{"add", &rules_add}, {"param", &rules_param}, {"tag", &rules_tag}});
    push_lib_table(state, host, "systems",
                   {
                       {"disable", &systems_enable<false>},
                       {"enable", &systems_enable<true>},
                       {"replace", &systems_replace},
                       {"register", &systems_register},
                   });
}

} // namespace engine::sim
