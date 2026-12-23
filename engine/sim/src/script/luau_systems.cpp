#include "luau_callbacks_internal.hpp"

#include <engine/base/log.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <new>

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

int SystemsWrap(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "systems.wrap");
    const StrID id{CheckedName(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const bool exists = host.pending ? host.pending->HasSystem(id) : host.world.Scheduler().HasSystem(id);
    if (!exists) {
        lua_pushboolean(state, 0);
        return 1;
    }
    const int ref = lua_ref(state, 2);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 order = host.SystemOrderFor(rt);
    const u64 seq = rt.system_wrappers.size();
    rt.system_wrappers.push_back({id, ref, order, seq});
    if (!host.pending) {
        host.AddSystemWrapper(id, Host::SystemWrapperRef{Str(host.current_mod_id), ref, order, seq});
        (void)host.EnsureTrampoline(id);
    }
    lua_pushboolean(state, 1);
    return 1;
}

int SystemsSetPriority(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "systems.set_priority");
    const StrID id{CheckedName(state, 1)};
    const i32 priority = luau_callbacks_detail::CheckedPriority(state, 2);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    bool ok = false;
    if (host.pending) {
        ok = host.pending->HasSystem(id);
    } else {
        ok = host.world.Scheduler().SetPriority(id, priority);
    }
    if (ok) {
        if (auto own = std::ranges::find(rt.registered_systems, id, &Host::SavedSystem::id);
            own != rt.registered_systems.end()) {
            own->priority = priority;
        }
        auto pit = std::ranges::find(rt.priority_overrides, id, &Host::SavedPriorityOverride::id);
        if (pit == rt.priority_overrides.end()) {
            rt.priority_overrides.push_back({id, priority});
        } else {
            pit->priority = priority;
        }
    }
    lua_pushboolean(state, ok ? 1 : 0);
    return 1;
}

int SystemsHas(lua_State* state) {
    auto& host = *GetHost(state);
    const StrID id{CheckedName(state, 1)};
    const bool exists = host.pending ? host.pending->HasSystem(id) : host.world.Scheduler().HasSystem(id);
    lua_pushboolean(state, exists ? 1 : 0);
    return 1;
}

struct WrapChainState {
    Host* host = nullptr;
    entt::registry* reg = nullptr;
    const SystemFn* base = nullptr;
    std::vector<std::pair<Str, int>> chain;
    usize next_index = 0;
    f64 current_dt = 0.0;
    bool active = true;
};

struct WrapStepData {
    std::shared_ptr<WrapChainState> chain;
    usize step_index = 0;
    f64 default_dt = 0.0;
};

void DestroyWrapStep(lua_State*, void* raw) {
    static_cast<WrapStepData*>(raw)->~WrapStepData();
}

void InvokeWrapChain(const std::shared_ptr<WrapChainState>& chain, f64 dt);

int WrapNextTrampoline(lua_State* state) {
    auto* step = static_cast<WrapStepData*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!step || !step->chain || !step->chain->active) {
        luaL_error(state, "system wrapper next function expired");
    }
    f64 next_dt = step->default_dt;
    if (!lua_isnoneornil(state, 1)) {
        if (!ReadNumber(state, 1, next_dt)) {
            luaL_error(state, "system wrapper next dt must be a finite number");
        }
    }
    const auto chain = step->chain;
    const usize saved_index = chain->next_index;
    chain->next_index = step->step_index + 1u;
    try {
        InvokeWrapChain(chain, next_dt);
    } catch (...) {
        chain->next_index = saved_index;
        throw;
    }
    chain->next_index = saved_index;
    return 0;
}

void InvokeWrapChain(const std::shared_ptr<WrapChainState>& chain, f64 dt) {
    if (chain->next_index >= chain->chain.size()) {
        (*chain->base)(*chain->reg, dt);
        return;
    }
    const usize step_index = chain->next_index++;
    const auto& [mod_id, fn_ref] = chain->chain[step_index];
    Host& host = *chain->host;
    lua_State* state = host.l;
    const int base_top = lua_gettop(state);
    lua_getref(state, fn_ref);
    lua_pushnumber(state, dt);
    void* mem = lua_newuserdatadtor(state, sizeof(WrapStepData), &DestroyWrapStep);
    new (mem) WrapStepData{chain, step_index, dt};
    lua_pushcclosure(state, &WrapNextTrampoline, "next_fn", 1);
    if (host.CallLuaRef(mod_id, fn_ref, 2, 0) != 0) {
        if (lua_type(state, -1) == LUA_TSTRING) {
            usize elen = 0;
            const char* eraw = lua_tolstring(state, -1, &elen);
            ENGINE_LOG_CH_WARN(core::LogChannel::Mods, Str("Luau system wrapper error in '") + mod_id + "': " +
                                                           Str(StrView{eraw, elen}));
        }
    }
    lua_settop(state, base_top);
}

} // namespace

void LuauHost::Impl::AddSystemWrapper(StrID system_id, SystemWrapperRef wrapper) {
    auto& list = system_wrappers[system_id];
    const auto pos = std::ranges::find_if(list, [&](const SystemWrapperRef& existing) {
        return existing.mod_order > wrapper.mod_order ||
               (existing.mod_order == wrapper.mod_order && existing.seq > wrapper.seq);
    });
    list.insert(pos, std::move(wrapper));
}

bool LuauHost::Impl::EnsureTrampoline(StrID system_id) {
    if (wrapped_systems.contains(system_id)) return true;
    const bool ok = world.Scheduler().WrapSystem(
        system_id, [this, alive = alive_token, system_id](entt::registry& reg, f64 dt, const SystemFn& next) {
            if (!alive->load(std::memory_order_acquire)) {
                next(reg, dt);
                return;
            }
            RunWrappedSystem(system_id, reg, dt, next);
        });
    if (ok) wrapped_systems.insert_or_assign(system_id, true);
    return ok;
}

void LuauHost::Impl::RunWrappedSystem(StrID system_id, entt::registry& reg, f64 dt, const SystemFn& base) {
    const auto it = system_wrappers.find(system_id);
    if (it == system_wrappers.end() || it->second.empty() || !l) {
        base(reg, dt);
        return;
    }
    std::vector<std::pair<Str, int>> chain;
    chain.reserve(it->second.size());
    for (auto rit = it->second.rbegin(); rit != it->second.rend(); ++rit) {
        chain.emplace_back(rit->mod_id, rit->fn_ref);
    }
    auto state = std::make_shared<WrapChainState>(WrapChainState{this, &reg, &base, std::move(chain), 0, dt, true});
    struct ActiveGuard {
        std::shared_ptr<WrapChainState> st;
        ~ActiveGuard() { st->active = false; }
    } guard{state};
    InvokeWrapChain(state, dt);
}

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
                     {"wrap", &SystemsWrap},
                     {"set_priority", &SystemsSetPriority},
                     {"has", &SystemsHas},
                     {"register", &SystemsRegister},
                 });
}

} // namespace luau_callbacks_detail

} // namespace sim
