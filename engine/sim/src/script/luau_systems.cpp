#include "luau_callbacks_internal.hpp"

#include <algorithm>

namespace sim {
namespace {

using Host = LuauHost::Impl;
using Runtime = Host::ModRuntime;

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

template <bool Enabled> int systems_enable(lua_State* state) {
    auto& host = luau_callbacks_detail::registration_host(state, Enabled ? "systems.enable" : "systems.disable");
    const StrID id{checked_name(state, 1)};
    const bool ok =
        luau_callbacks_detail::apply_system_override(host, host.mod_runtime(host.current_mod_id), id, Enabled);
    return luau_callbacks_detail::registration_result(state, ok);
}

int systems_replace(lua_State* state) {
    auto& host = luau_callbacks_detail::registration_host(state, "systems.replace");
    const StrID id{checked_name(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    const bool ok =
        luau_callbacks_detail::apply_system_override(host, host.mod_runtime(host.current_mod_id), id, true, ref);
    return luau_callbacks_detail::registration_result(state, ok, ref);
}

bool register_system(Host& host, SimPhase phase, StrID id, i32 priority, int ref) {
    auto& rt = host.mod_runtime(host.current_mod_id);
    auto& scheduler = host.world.scheduler();
    const auto own = std::ranges::find(rt.registered_systems, id, &Host::SavedSystem::id);
    if (own == rt.registered_systems.end()) {
        auto fn = luau_callbacks_detail::make_system(host, ref);
        if (host.pending) {
            if (!host.pending->register_system(id)) return false;
        } else if (!scheduler.try_register_system(phase, id, fn, priority))
            return false;
        host.system_order_for(rt);
        rt.registered_systems.push_back({phase, id, priority, std::move(fn), ref});
        return true;
    }
    if (own->phase != phase || (!host.pending && !scheduler.set_priority(id, priority))) return false;
    if (!luau_callbacks_detail::apply_system_override(host, rt, id, true, ref)) {
        if (!host.pending) (void)scheduler.set_priority(id, own->priority);
        return false;
    }
    own->priority = priority;
    return true;
}

int systems_register(lua_State* state) {
    auto& host = luau_callbacks_detail::registration_host(state, "systems.register");
    const auto phase = checked_phase(state);
    const StrID id{checked_name(state, 2)};
    luaL_checktype(state, 3, LUA_TFUNCTION);
    const i32 priority = lua_isnoneornil(state, 4) ? 0 : luau_callbacks_detail::checked_priority(state, 4);
    const int ref = lua_ref(state, 3);
    return luau_callbacks_detail::registration_result(state, register_system(host, phase, id, priority, ref), ref);
}

} // namespace

namespace luau_callbacks_detail {

SystemFn make_system(Host& host, int ref) {
    return [&host, alive = host.alive_token, mod = Str(host.current_mod_id), ref](entt::registry&, f64 dt) {
        if (alive->load(std::memory_order_acquire)) call_one(host, mod, ref, dt);
    };
}

bool apply_system_override(Host& host, Runtime& rt, StrID id, bool enabled, int ref) {
    auto& layers = rt.system_overrides;
    const auto it = std::ranges::find(layers, id, &Host::SavedSystemOverride::id);
    Host::SavedSystemOverride update{id, {}, enabled, ref};
    if (ref != LUA_NOREF)
        update.replacement = make_system(host, ref);
    else if (it != layers.end()) {
        update.replacement = it->replacement;
        update.fn_ref = it->fn_ref;
    }
    const StrID owner{host.current_mod_id};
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

void register_luau_systems(lua_State* state, Host* host) {
    push_lib_table(state, host, "systems",
                   {
                       {"disable", &systems_enable<false>},
                       {"enable", &systems_enable<true>},
                       {"replace", &systems_replace},
                       {"register", &systems_register},
                   });
}

} // namespace luau_callbacks_detail

} // namespace sim
