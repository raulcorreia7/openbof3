#include <engine/core/log.hpp>

#include "luau_values.hpp"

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

i32 checked_priority(lua_State* state, int index) {
    i32 priority{};
    if (!read_number(state, index, priority)) luaL_error(state, "Priority must be a finite 32-bit integer");
    return priority;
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
    const int ref = lua_ref(state, 2);
    auto& rt = host.mod_runtime(host.current_mod_id);
    const u64 order = host.system_order_for(rt);
    if (!host.pending) {
        host.connect_events();
        host.add_event_handler(id, {Str(host.current_mod_id), ref, order, rt.registered_events.size()});
    }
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
    const auto order = host.system_order_for(rt);
    if (host.pending) {
        if (!host.pending->has_system(id)) return false;
    } else if (!host.world.scheduler().set_override(id, owner, order, update.replacement, enabled)) {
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
        if (host.pending) {
            if (!host.pending->register_system(id)) return false;
        } else if (!scheduler.try_register_system(phase, id, fn, priority))
            return false;
        host.system_order_for(rt);
        rt.registered_systems.push_back({phase, id, priority, std::move(fn), ref});
        return true;
    }
    if (own->phase != phase || (!host.pending && !scheduler.set_priority(id, priority))) return false;
    if (!apply_override(host, rt, id, true, ref)) {
        if (!host.pending) (void)scheduler.set_priority(id, own->priority);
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

void LuauHost::Impl::connect_events() {
    if (event_bridge.active()) return;
    event_bridge = world.event_bus().subscribe<LuauNamedEvent>([this](const LuauNamedEvent& event) {
        const auto it = event_handlers.find(event.name);
        if (it == event_handlers.end()) return;
        for (const auto& handler : it->second) call_one(*this, handler.mod_id, handler.fn_ref, event.payload);
    });
}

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

void push_lib_table(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    lua_createtable(state, 0, static_cast<int>(functions.size()));
    for (const auto& [key, fn] : functions) {
        lua_pushlightuserdata(state, host);
        lua_pushcclosure(state, fn, key, 1);
        lua_setfield(state, -2, key);
    }
    lua_setglobal(state, name);
}

bool LuauHost::Impl::callbacks_live() const noexcept {
    return callback_dispatch_depth != 0 || world.dispatching();
}

int LuauHost::Impl::call_lua_ref(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context) {
    if (!L || fn_ref == LUA_NOREF) return LUA_ERRRUN;
    return invoke(mod_id, nargs, nresults, true, context);
}

int LuauHost::Impl::invoke(StrView mod_id, int nargs, int nresults, bool callback, const LuauRuleContext* context) {
    struct Frame {
        Impl& host;
        StrView mod{host.current_mod_id};
        const LuauRuleContext* rule{host.active_rule};
        u32 depth{host.callback_dispatch_depth};
        u64 ticks{host.interrupt_ticks};
        bool armed{host.interrupt_armed};
        ~Frame() {
            host.current_mod_id = mod;
            host.active_rule = rule;
            host.callback_dispatch_depth = depth;
            host.interrupt_ticks = ticks;
            host.interrupt_armed = armed;
        }
    };
    const Frame frame{*this};
    current_mod_id = mod_id;
    active_rule = context;
    if (callback) ++callback_dispatch_depth;
    interrupt_ticks = 0;
    interrupt_armed = true;
    return lua_pcall(L, nargs, nresults, 0);
}

Expected<Str, LuauError> LuauHost::activate_option(StrView mod_id, StrView id, i32 value) {
    const auto mod = impl_->mods.find(mod_id);
    if (mod == impl_->mods.end()) return std::unexpected(LuauError{"Unknown mod"});
    const auto& rt = mod->second;
    const auto option = std::ranges::find(rt.options, id, &LuauOption::id);
    if (option == rt.options.end() || option->page()) return std::unexpected(LuauError{"Unknown control"});
    if (option->editable() && (value < option->minimum || value > option->maximum)) {
        return std::unexpected(LuauError{"Control value out of range"});
    }

    const auto callback = rt.option_callbacks.find(option->id);
    if (callback == rt.option_callbacks.end()) return Str{};
    auto* state = impl_->L;
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle) {
        lua_pushboolean(state, value != 0);
    } else if (option->editable()) {
        lua_pushinteger(state, value);
    }
    const int rc = impl_->call_lua_ref(mod_id, callback->second, option->editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

} // namespace engine::sim
