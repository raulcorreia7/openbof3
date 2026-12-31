#include <engine/core/log/log.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include "luau_values.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <ranges>

namespace sim {
namespace {

using Host = LuauHost::Impl;
using Runtime = Host::ModRuntime;

constexpr StrID kWrapOverrideOwner{"__luau_wrap__"};
constexpr u64 kWrapOverrideOrder = std::numeric_limits<u64>::max();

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
    auto& host = internal::RegistrationHost(state, Enabled ? "systems.enable" : "systems.disable");
    const StrID id{CheckedName(state, 1)};
    const bool ok = internal::ApplySystemOverride(host, host.EnsureModRuntime(host.current_mod_id), id, Enabled);
    return internal::RegistrationResult(state, ok);
}

int SystemsReplace(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "systems.replace");
    const StrID id{CheckedName(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    const bool ok = internal::ApplySystemOverride(host, host.EnsureModRuntime(host.current_mod_id), id, true, ref);
    return internal::RegistrationResult(state, ok, ref);
}

bool RegisterSystem(Host& host, SimPhase phase, StrID id, i32 priority, int ref) {
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    auto& scheduler = host.world.Scheduler();
    const auto own = std::ranges::find(rt.registered_systems, id, &Host::SavedSystem::id);
    if (own == rt.registered_systems.end()) {
        auto fn = internal::MakeSystem(host, ref);
        if (host.pending) {
            if (!host.pending->RegisterSystem(id)) return false;
        } else if (!scheduler.TryRegisterSystem(phase, id, fn, priority))
            return false;
        host.SystemOrderFor(rt);
        rt.registered_systems.push_back({phase, id, priority, std::move(fn), ref});
        return true;
    }
    if (own->phase != phase || (!host.pending && !scheduler.SetPriority(id, priority))) return false;
    if (!internal::ApplySystemOverride(host, rt, id, true, ref)) {
        if (!host.pending) (void)scheduler.SetPriority(id, own->priority);
        return false;
    }
    own->priority = priority;
    return true;
}

int SystemsRegister(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "systems.register");
    const auto phase = CheckedPhase(state);
    const StrID id{CheckedName(state, 2)};
    constexpr int kSystemCallbackArgIndex = 3;
    luaL_checktype(state, kSystemCallbackArgIndex, LUA_TFUNCTION);
    const i32 priority = lua_isnoneornil(state, 4) ? 0 : internal::CheckedPriority(state, 4);
    const int ref = lua_ref(state, 3);
    return internal::RegistrationResult(state, RegisterSystem(host, phase, id, priority, ref), ref);
}

int SystemsWrap(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "systems.wrap");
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
        host.SyncWrapOverride(id);
    }
    lua_pushboolean(state, 1);
    return 1;
}

int SystemsSetPriority(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "systems.set_priority");
    const StrID id{CheckedName(state, 1)};
    const i32 priority = internal::CheckedPriority(state, 2);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const bool ok = host.pending ? host.pending->HasSystem(id) : host.world.Scheduler().HasSystem(id);
    if (ok) {
        host.SystemOrderFor(rt);
        if (!host.pending) host.RecordBasePriority(id);
        auto pit = std::ranges::find(rt.priority_overrides, id, &Host::SavedPriorityOverride::id);
        if (pit == rt.priority_overrides.end()) {
            rt.priority_overrides.push_back({id, priority});
        } else {
            pit->priority = priority;
        }
        if (!host.pending) host.SyncSystemPriority(id);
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

struct WrapStepData {
    Host* host = nullptr;
    u64 token = 0u;
    usize step_index = 0u;
    f64 default_dt = 0.0;
};

[[nodiscard]] Host::ActiveWrapFrame* FindActiveWrapFrame(Host& host, u64 token) noexcept {
    for (usize i = host.active_wrap_frames.size(); i > 0u; --i) {
        auto& frame = host.active_wrap_frames[i - 1u];
        if (frame.token == token) return &frame;
    }
    return nullptr;
}

void InvokeWrapChain(Host& host, u64 token, f64 dt);

int WrapNextTrampoline(lua_State* state) {
    auto* step = static_cast<WrapStepData*>(lua_touserdata(state, lua_upvalueindex(1)));
    Host::ActiveWrapFrame* frame =
        (step != nullptr && step->host != nullptr) ? FindActiveWrapFrame(*step->host, step->token) : nullptr;
    if (frame == nullptr) {
        luaL_error(state, "system wrapper next function expired");
    }
    f64 next_dt = step->default_dt;
    if (!lua_isnoneornil(state, 1)) {
        if (!ReadNumber(state, 1, next_dt)) {
            luaL_error(state, "system wrapper next dt must be a finite number");
        }
    }
    const usize saved_index = frame->next_index;
    frame->next_index = step->step_index + 1u;
    try {
        InvokeWrapChain(*step->host, step->token, next_dt);
    } catch (...) {
        if (auto* cur = FindActiveWrapFrame(*step->host, step->token)) cur->next_index = saved_index;
        throw;
    }
    if (auto* cur = FindActiveWrapFrame(*step->host, step->token)) cur->next_index = saved_index;
    return 0;
}

void InvokeWrapChain(Host& host, u64 token, f64 dt) {
    Host::ActiveWrapFrame* frame = FindActiveWrapFrame(host, token);
    if (frame == nullptr || frame->chain == nullptr || frame->base == nullptr) return;
    if (frame->next_index >= frame->chain->entries.size()) {
        (*frame->base)(dt);
        return;
    }
    const usize step_index = frame->next_index++;
    const auto& entry = frame->chain->entries[step_index];
    const StrView mod_id = entry.mod_id;
    const int fn_ref = entry.fn_ref;
    const auto mit = host.mods.find(mod_id);
    if (mit == host.mods.end() || !mit->second.vm || mit->second.vm->thread_l == nullptr) {
        InvokeWrapChain(host, token, dt);
        return;
    }
    auto& rt = mit->second;
    lua_State* state = rt.vm->thread_l;
    const int base_top = lua_gettop(state);
    lua_getref(state, fn_ref);
    lua_pushnumber(state, dt);

    const usize depth = rt.wrap_step_depth++;
    if (depth >= rt.wrap_step_pool.size()) {
        void* mem = lua_newuserdata(state, sizeof(WrapStepData));
        new (mem) WrapStepData{};
        lua_pushcclosure(state, &WrapNextTrampoline, "next_fn", 1);
        const int closure_ref = lua_ref(state, -1);
        lua_pop(state, 1);
        rt.wrap_step_pool.push_back(Host::PooledWrapStep{mem, closure_ref});
    }
    auto& pooled = rt.wrap_step_pool[depth];
    auto* step_data = static_cast<WrapStepData*>(pooled.userdata);
    *step_data = WrapStepData{&host, token, step_index, dt};
    auto depth_guard = core::raii::MakeScopeExit([&rt, step_data] {
        step_data->host = nullptr;
        step_data->token = 0u;
        --rt.wrap_step_depth;
    });
    lua_getref(state, pooled.closure_ref);

    if (host.CallLuaRef(mod_id, fn_ref, 2, 0) != 0) {
        if (lua_type(state, -1) == LUA_TSTRING) {
            usize elen = 0;
            const char* eraw = lua_tolstring(state, -1, &elen);
            ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                               Str("Luau system wrapper error in '") + Str(mod_id) + "': " + Str(StrView{eraw, elen}));
        }
    }
    lua_settop(state, base_top);
}

} // namespace

void LuauHost::Impl::RebuildFlatWrapChain(StrID system_id) {
    const auto it = system_wrappers.find(system_id);
    if (it == system_wrappers.end() || it->second.empty()) {
        flat_wrap_chains.erase(system_id);
        return;
    }
    auto& flat = flat_wrap_chains[system_id];
    flat.entries.clear();
    flat.entries.reserve(it->second.size());
    for (const auto& entry : std::views::reverse(it->second)) {
        flat.entries.push_back(FlatWrapEntry{entry.mod_id, entry.fn_ref});
    }
}

void LuauHost::Impl::AddSystemWrapper(StrID system_id, SystemWrapperRef wrapper) {
    auto& list = system_wrappers[system_id];
    const auto pos = std::ranges::find_if(list, [&](const SystemWrapperRef& existing) {
        return existing.mod_order > wrapper.mod_order ||
               (existing.mod_order == wrapper.mod_order && existing.seq > wrapper.seq);
    });
    list.insert(pos, std::move(wrapper));
    RebuildFlatWrapChain(system_id);
}

bool LuauHost::Impl::EnsureTrampoline(StrID system_id) {
    if (wrapped_systems.contains(system_id)) return true;
    const bool ok =
        world.Scheduler().WrapSystem(system_id, [this, alive = alive_token, system_id](f64 dt, const SystemFn& next) {
            if (!alive->load(std::memory_order_acquire)) {
                next(dt);
                return;
            }
            RunWrappedSystem(system_id, dt, next);
        });
    if (ok) wrapped_systems.insert_or_assign(system_id, true);
    return ok;
}

void LuauHost::Impl::RunWrappedSystem(StrID system_id, f64 dt, const SystemFn& base) {
    const auto it = flat_wrap_chains.find(system_id);
    if (it == flat_wrap_chains.end() || it->second.entries.empty()) {
        base(dt);
        return;
    }
    const u64 token = next_wrap_token++;
    if (next_wrap_token == 0u) next_wrap_token = 1u;
    active_wrap_frames.push_back(ActiveWrapFrame{&it->second, &base, 0u, token});
    auto guard = core::raii::MakeScopeExit([this] { active_wrap_frames.pop_back(); });
    InvokeWrapChain(*this, token, dt);
}

Opt<SystemFn> LuauHost::Impl::FindActiveReplacement(StrID system_id, StrView exclude_mod) const {
    const SystemFn* best = nullptr;
    u64 best_order = 0u;
    StrID best_owner{};
    for (const auto& [mod_id, rt] : mods) {
        if (!exclude_mod.empty() && mod_id == exclude_mod) continue;
        const auto it = std::ranges::find(rt.system_overrides, system_id, &SavedSystemOverride::id);
        if (it == rt.system_overrides.end() || !it->replacement) continue;
        const StrID owner{mod_id};
        if (best == nullptr || rt.system_order > best_order || (rt.system_order == best_order && owner > best_owner)) {
            best = &it->replacement;
            best_order = rt.system_order;
            best_owner = owner;
        }
    }
    return best != nullptr ? Opt<SystemFn>{*best} : std::nullopt;
}

void LuauHost::Impl::SyncWrapOverride(StrID system_id, StrView exclude_mod) {
    const auto wit = system_wrappers.find(system_id);
    const bool has_wrappers = (wit != system_wrappers.end() && !wit->second.empty());
    const bool has_replacement = has_wrappers && FindActiveReplacement(system_id, exclude_mod).has_value();
    if (has_replacement && world.Scheduler().HasSystem(system_id)) {
        auto trampoline = [this, alive = alive_token, system_id](f64 dt) {
            if (!alive->load(std::memory_order_acquire)) return;
            if (auto rep = FindActiveReplacement(system_id)) {
                RunWrappedSystem(system_id, dt, *rep);
            }
        };
        if (world.Scheduler().SetOverride(system_id, kWrapOverrideOwner, kWrapOverrideOrder, std::move(trampoline),
                                          std::nullopt)) {
            wrap_override_systems.insert_or_assign(system_id, true);
        }
        return;
    }
    if (wrap_override_systems.erase(system_id) > 0u) {
        world.Scheduler().RetireOverride(system_id, kWrapOverrideOwner);
    }
}

void LuauHost::Impl::RecordBasePriority(StrID system_id) {
    if (base_system_priorities.contains(system_id)) return;
    if (const Opt<i32> orig = world.Scheduler().Priority(system_id)) {
        base_system_priorities.emplace(system_id, *orig);
    }
}

void LuauHost::Impl::SyncSystemPriority(StrID system_id, StrView exclude_mod) {
    bool found = false;
    i32 best_priority = 0;
    u64 best_order = 0u;
    StrID best_owner{};
    for (const auto& [mod_id, rt] : mods) {
        if (!exclude_mod.empty() && mod_id == exclude_mod) continue;
        const auto it = std::ranges::find(rt.priority_overrides, system_id, &SavedPriorityOverride::id);
        if (it == rt.priority_overrides.end()) continue;
        const StrID owner{mod_id};
        if (!found || rt.system_order > best_order || (rt.system_order == best_order && owner > best_owner)) {
            found = true;
            best_priority = it->priority;
            best_order = rt.system_order;
            best_owner = owner;
        }
    }
    if (found) {
        RecordBasePriority(system_id);
        (void)world.Scheduler().SetPriority(system_id, best_priority);
        return;
    }
    if (const auto it = base_system_priorities.find(system_id); it != base_system_priorities.end()) {
        (void)world.Scheduler().SetPriority(system_id, it->second);
        base_system_priorities.erase(it);
    }
}

} // namespace sim

namespace sim::internal {

SystemFn MakeSystem(Host& host, int ref) {
    return [&host, alive = host.alive_token, mod = Str(host.current_mod_id), ref](f64 dt) {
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
        if (ref != LUA_NOREF && rt.vm && rt.vm->thread_l) lua_unref(rt.vm->thread_l, it->fn_ref);
        *it = std::move(update);
    }
    if (!host.pending) host.SyncWrapOverride(id);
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

} // namespace sim::internal

namespace sim {} // namespace sim
