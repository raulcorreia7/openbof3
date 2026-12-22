#include "luau_callbacks_internal.hpp"

#include <algorithm>

namespace sim {
namespace {

using Host = LuauHost::Impl;
using Runtime = Host::ModRuntime;

SimPhase CheckedPhase(lua_State* state) {
    const auto name = CheckedName(state, 1);
    if (name == "PreSim") return SimPhase::PreSim;
    if (name == "Input") return SimPhase::Input;
    if (name == "Sim") return SimPhase::Sim;
    if (name == "Rules") return SimPhase::Rules;
    if (name == "Physics") return SimPhase::Physics;
    if (name == "PostSim") return SimPhase::PostSim;
    if (name == "RenderPrep") return SimPhase::RenderPrep;
    luaL_error(state, "Unknown system phase");
}

template <bool Enabled> int SystemsEnable(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, Enabled ? "systems.enable" : "systems.disable");
    const StrID id{CheckedName(state, 1)};
    const bool ok =
        luau_callbacks_detail::ApplySystemOverride(host, host.EnsureModRuntime(host.current_mod_id), id, Enabled);
    return luau_callbacks_detail::RegistrationResult(state, ok);
}

int SystemsReplace(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "systems.replace");
    const StrID id{CheckedName(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    const bool ok =
        luau_callbacks_detail::ApplySystemOverride(host, host.EnsureModRuntime(host.current_mod_id), id, true, ref);
    return luau_callbacks_detail::RegistrationResult(state, ok, ref);
}

bool RegisterSystem(Host& host, SimPhase phase, StrID id, i32 priority, int ref) {
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    auto& scheduler = host.world.Scheduler();
    const auto own = std::ranges::find(rt.registered_systems, id, &Host::SavedSystem::id);
    if (own == rt.registered_systems.end()) {
        auto fn = luau_callbacks_detail::MakeSystem(host, ref);
        if (host.pending) {
            if (!host.pending->RegisterSystem(id)) return false;
        } else if (!scheduler.TryRegisterSystem(phase, id, fn, priority))
            return false;
        host.SystemOrderFor(rt);
        rt.registered_systems.push_back({phase, id, priority, std::move(fn), ref});
        return true;
    }
    if (own->phase != phase || (!host.pending && !scheduler.SetPriority(id, priority))) return false;
    if (!luau_callbacks_detail::ApplySystemOverride(host, rt, id, true, ref)) {
        if (!host.pending) (void)scheduler.SetPriority(id, own->priority);
        return false;
    }
    own->priority = priority;
    return true;
}

int SystemsRegister(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "systems.register");
    const auto phase = CheckedPhase(state);
    const StrID id{CheckedName(state, 2)};
    constexpr int kSystemCallbackArgIndex = 3;
    luaL_checktype(state, kSystemCallbackArgIndex, LUA_TFUNCTION);
    const i32 priority = lua_isnoneornil(state, 4) ? 0 : luau_callbacks_detail::CheckedPriority(state, 4);
    const int ref = lua_ref(state, 3);
    return luau_callbacks_detail::RegistrationResult(state, RegisterSystem(host, phase, id, priority, ref), ref);
}

} // namespace

namespace luau_callbacks_detail {

SystemFn MakeSystem(Host& host, int ref) {
    return [&host, alive = host.alive_token, mod = Str(host.current_mod_id), ref](entt::registry&, f64 dt) {
        if (alive->load(std::memory_order_acquire)) CallOne(host, mod, ref, dt);
    };
}

bool ApplySystemOverride(Host& host, Runtime& rt, StrID id, bool enabled, int ref) {
    auto& layers = rt.system_overrides;
    const auto it = std::ranges::find(layers, id, &Host::SavedSystemOverride::id);
    Host::SavedSystemOverride update{id, {}, enabled, ref};
    if (ref != LUA_NOREF)
        update.replacement = MakeSystem(host, ref);
    else if (it != layers.end()) {
        update.replacement = it->replacement;
        update.fn_ref = it->fn_ref;
    }
    const StrID owner{host.current_mod_id};
    const auto order = host.SystemOrderFor(rt);
    if (host.pending) {
        if (!host.pending->HasSystem(id)) return false;
    } else if (!host.world.Scheduler().SetOverride(id, owner, order, update.replacement, enabled)) {
        return false;
    }
    if (it == layers.end())
        layers.push_back(std::move(update));
    else {
        if (ref != LUA_NOREF) lua_unref(host.l, it->fn_ref);
        *it = std::move(update);
    }
    return true;
}

void RegisterLuauSystems(lua_State* state, Host* host) {
    PushLibTable(state, host, "systems",
                 {
                     {"disable", &SystemsEnable<false>},
                     {"enable", &SystemsEnable<true>},
                     {"replace", &SystemsReplace},
                     {"register", &SystemsRegister},
                 });
}

} // namespace luau_callbacks_detail

} // namespace sim
