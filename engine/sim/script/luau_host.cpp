#include <engine/core/log/log.hpp>
#include <engine/core/random/rng.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace sim {

namespace {

constexpr StrID kNthTickSystemId{"__luau_nth_tick__"};
constexpr StrID kTimerSystemId{"__luau_timers__"};
constexpr cstr kRngRegistryKey = "__luau_rng_state__";

} // namespace

LuauHost::Impl::Impl(SimRuntime& w, LuauQuotas q) : QuotaState{q}, world(w) {
    l = luau_sandbox::CreateSandboxedState(*this, &internal::LuauSafeRequire, this);
    if (l == nullptr) return;

    RegisterLuauModBridge(l, this);
    RegisterLuauCallbacks(l, this);
    luaL_sandbox(l);
}

LuauHost::Impl::~Impl() {
    try {
        if (alive_token) alive_token->store(false, std::memory_order_release);
        ClearControls();
        wrap_step_pool.clear();
        wrap_step_depth = 0u;
        if (l != nullptr) {
            lua_close(l);
            l = nullptr;
        }
    } catch (...) {
        if (l != nullptr) {
            lua_close(l);
            l = nullptr;
        }
    }
}

void LuauHost::Impl::ClearControls() {
    event_bridge.Reset();
    structured_event_bridge.Reset();
    script_hook_bridge.Reset();
    if (nth_tick_system_registered) {
        world.Scheduler().RetireSystem(kNthTickSystemId);
        nth_tick_system_registered = false;
    }
    nth_tick_handlers.clear();
    ++nth_tick_generation;
    if (timer_system_registered) {
        world.Scheduler().RetireSystem(kTimerSystemId);
        timer_system_registered = false;
    }
    active_timers.clear();
    ++timer_generation;
    game_hooks.clear();
    ++game_hooks_generation;
    remote_interfaces.clear();
    commands.clear();
    gui_tree.ClearAll();
    const StrID wrap_owner{"__luau_wrap__"};
    for (const auto& [sys_id, _] : wrap_override_systems) world.Scheduler().RetireOverride(sys_id, wrap_owner);
    wrap_override_systems.clear();
    for (const auto& [sys_id, orig_prio] : base_system_priorities)
        (void)world.Scheduler().SetPriority(sys_id, orig_prio);
    base_system_priorities.clear();
    for (auto& [mod_id, rt] : mods) {
        DetachModHooks(mod_id, rt);
        UnrefModRuntime(rt);
    }
    event_handlers.clear();
    ++event_handlers_generation;
    system_wrappers.clear();
    flat_wrap_chains.clear();
    mods.clear();
    rule_errors.clear();
}

void LuauHost::Impl::SyncNthTickSystem() {
    const bool needed = !nth_tick_handlers.empty();
    if (needed && !nth_tick_system_registered) {
        nth_tick_system_registered = world.Scheduler().TryRegisterSystem(
            SimPhase::Sim, kNthTickSystemId,
            [this, alive = alive_token](f64) {
                if (!alive->load(std::memory_order_acquire)) return;
                ++current_tick;
                DispatchNthTick(current_tick);
            },
            0);
    } else if (!needed && nth_tick_system_registered) {
        world.Scheduler().RetireSystem(kNthTickSystemId);
        nth_tick_system_registered = false;
    }
}

void LuauHost::Impl::DispatchNthTick(u64 tick) {
    if (!l || nth_tick_handlers.empty()) return;
    const u64 gen = nth_tick_generation;
    for (const NthTickHandlerRef& h : nth_tick_handlers) {
        if (h.interval == 0u || (tick % h.interval) != 0u) continue;
        lua_getref(l, h.fn_ref);
        lua_createtable(l, 0, 2);
        lua_pushnumber(l, static_cast<f64>(tick));
        lua_setfield(l, -2, "tick");
        lua_pushnumber(l, static_cast<f64>(h.interval));
        lua_setfield(l, -2, "nth_tick");
        if (CallLuaRef(h.mod_id, h.fn_ref, 1, 0) != 0) {
            if (lua_type(l, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("script.on_nth_tick error in '") + h.mod_id + "': " + lua_tostring(l, -1));
            }
            lua_pop(l, 1);
        }
        if (nth_tick_generation != gen) break;
    }
}

void LuauHost::Impl::RecomputeIdentity() {
    std::vector<PackIdentityEntry> entries;
    entries.reserve(active_pack_digests.size());
    for (const auto& [id, digest] : active_pack_digests) entries.push_back(PackIdentityEntry{id, digest});
    identity = ComputeSimulationIdentity(entries, settings.CanonicalStartupBytes(),
                                         settings.CanonicalRuntimeGlobalBytes(), registry_map.CanonicalBytes());
}

bool LuauHost::Impl::CommitLivePrototypeChanges() {
    prototypes.Freeze();
    const u64 gen = prototypes.Generation();
    if (gen == last_synced_prototype_generation) return false;
    registry_map.SyncFromPrototypes(prototypes);
    RecomputeIdentity();
    if (pending != nullptr) return true;
    last_synced_prototype_generation = gen;
    if (prototype_change_hook) prototype_change_hook(prototypes, gen);
    return true;
}

u64 LuauHost::Impl::SystemOrderFor(ModRuntime& rt) noexcept {
    if (rt.system_order == 0) {
        rt.system_order = next_system_order++;
        if (next_system_order == 0) next_system_order = 1;
    }
    return rt.system_order;
}

void LuauHost::Impl::AddEventHandler(StrID event_id, EventHandlerRef handler) {
    auto& list = event_handlers[event_id];
    const auto pos = std::ranges::find_if(list, [&](const EventHandlerRef& existing) {
        return existing.mod_order > handler.mod_order ||
               (existing.mod_order == handler.mod_order && existing.seq > handler.seq);
    });
    list.insert(pos, std::move(handler));
    ++event_handlers_generation;
}

void LuauHost::Impl::DetachModHooks(StrView mod_id, const ModRuntime& rt) {
    const StrID owner{mod_id};
    const StrID wrap_owner{"__luau_wrap__"};
    for (auto it = system_wrappers.begin(); it != system_wrappers.end();) {
        const StrID sys_id = it->first;
        const usize erased =
            std::erase_if(it->second, [mod_id](const SystemWrapperRef& w) { return w.mod_id == mod_id; });
        if (it->second.empty()) {
            it = system_wrappers.erase(it);
            flat_wrap_chains.erase(sys_id);
        } else {
            if (erased > 0u) RebuildFlatWrapChain(sys_id);
            ++it;
        }
    }
    for (const SavedSystemOverride& override : rt.system_overrides)
        world.Scheduler().RetireOverride(override.id, owner);
    for (const SavedSystemWrapper& wrap : rt.system_wrappers) SyncWrapOverride(wrap.id, mod_id);
    for (const SavedSystemOverride& override : rt.system_overrides) SyncWrapOverride(override.id, mod_id);
    for (const SavedPriorityOverride& prio : rt.priority_overrides) SyncSystemPriority(prio.id, mod_id);
    for (const SavedSystem& sys : rt.registered_systems) {
        wrapped_systems.erase(sys.id);
        if (wrap_override_systems.erase(sys.id) > 0u) world.Scheduler().RetireOverride(sys.id, wrap_owner);
        base_system_priorities.erase(sys.id);
        world.Scheduler().RetireSystem(sys.id);
    }
    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.Rules().find<LuauRuleContext>(rule.pipe_id))
            (void)pipe->DetachRule(rule.owner, rule.rule_id);
    }
    for (auto it = event_handlers.begin(); it != event_handlers.end();) {
        if (std::erase_if(it->second, [mod_id](const EventHandlerRef& h) { return h.mod_id == mod_id; }) > 0u) {
            ++event_handlers_generation;
        }
        it = it->second.empty() ? event_handlers.erase(it) : std::next(it);
    }
    if (std::erase_if(nth_tick_handlers, [mod_id](const NthTickHandlerRef& h) { return h.mod_id == mod_id; }) > 0u) {
        ++nth_tick_generation;
    }
    SyncNthTickSystem();
    if (std::erase_if(active_timers, [mod_id](const TimerEntry& t) { return t.mod_id == mod_id; }) > 0u) {
        ++timer_generation;
    }
    SyncTimerSystem();
    for (auto it = game_hooks.begin(); it != game_hooks.end();) {
        if (std::erase_if(it->second, [mod_id](const GameHookEntry& h) { return h.mod_id == mod_id; }) > 0u) {
            ++game_hooks_generation;
        }
        it = it->second.empty() ? game_hooks.erase(it) : std::next(it);
    }
}

void LuauHost::Impl::AttachModHooks(StrView mod_id, ModRuntime& rt) {
    std::vector<StrID> failed_base;
    for (const SavedSystem& sys : rt.registered_systems) {
        if (!world.Scheduler().TryRegisterSystem(sys.phase, sys.id, sys.fn, sys.priority)) {
            failed_base.push_back(sys.id);
        } else if (const auto wit = system_wrappers.find(sys.id);
                   wit != system_wrappers.end() && !wit->second.empty()) {
            (void)EnsureTrampoline(sys.id);
        }
    }

    if (!rt.system_overrides.empty()) {
        const StrID owner{mod_id};
        const u64 order = SystemOrderFor(rt);
        for (const SavedSystemOverride& override : rt.system_overrides) {
            if (!std::ranges::contains(failed_base, override.id)) {
                (void)world.Scheduler().RestoreOverride(override.id, owner, order, override.replacement,
                                                        override.enabled);
            }
        }
    }

    if (!rt.system_wrappers.empty()) {
        const Str mod_key(mod_id);
        for (const SavedSystemWrapper& wrap : rt.system_wrappers) {
            AddSystemWrapper(wrap.id, SystemWrapperRef{mod_key, wrap.fn_ref, wrap.mod_order, wrap.seq});
            (void)EnsureTrampoline(wrap.id);
        }
    }

    for (const SavedSystem& sys : rt.registered_systems) {
        if (std::ranges::contains(failed_base, sys.id)) continue;
        SyncWrapOverride(sys.id);
        SyncSystemPriority(sys.id);
    }
    for (const SavedSystemOverride& override : rt.system_overrides) {
        if (!std::ranges::contains(failed_base, override.id)) SyncWrapOverride(override.id);
    }
    for (const SavedSystemWrapper& wrap : rt.system_wrappers) SyncWrapOverride(wrap.id);
    for (const SavedPriorityOverride& prio : rt.priority_overrides) SyncSystemPriority(prio.id);

    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.Rules().TryGetOrCreate<LuauRuleContext>(rule.pipe_id)) {
            pipe->AddRule(rule.owner, rule.rule_id, rule.stage, rule.priority, rule.fn);
        }
    }

    if (!rt.registered_events.empty()) {
        ConnectEvents();
        const Str mod_key(mod_id);
        const u64 order = SystemOrderFor(rt);
        u64 seq = 0;
        for (const auto& [event_id, fn_ref] : rt.registered_events) {
            AddEventHandler(event_id, EventHandlerRef{mod_key, fn_ref, order, seq++});
        }
    }

    if (!rt.nth_tick_refs.empty()) {
        const Str mod_key(mod_id);
        const u64 order = SystemOrderFor(rt);
        u64 seq = 0;
        for (const auto& [interval, fn_ref] : rt.nth_tick_refs) {
            nth_tick_handlers.push_back(NthTickHandlerRef{mod_key, interval, fn_ref, order, seq++});
        }
        std::ranges::sort(nth_tick_handlers, [](const NthTickHandlerRef& a, const NthTickHandlerRef& b) {
            return std::tie(a.mod_order, a.interval, a.seq) < std::tie(b.mod_order, b.interval, b.seq);
        });
        ++nth_tick_generation;
        SyncNthTickSystem();
    }

    if (!rt.timers.empty()) {
        const Str mod_key(mod_id);
        for (const SavedTimer& t : rt.timers) {
            active_timers.push_back(TimerEntry{mod_key, t.id, t.interval_sec, t.remaining_sec, t.repeating, t.fn_ref});
        }
        ++timer_generation;
        SyncTimerSystem();
    }

    if (!rt.game_hooks.empty()) {
        const Str mod_key(mod_id);
        for (const SavedGameHook& h : rt.game_hooks) {
            AddGameHookEntry(h.name, GameHookEntry{mod_key, h.handle, h.priority, h.mod_order, h.seq, h.fn_ref});
        }
    }
}

void LuauHost::Impl::UnrefModRuntime(ModRuntime& rt) const {
    if (!l) return;
    for (const auto& system : rt.registered_systems) lua_unref(l, system.fn_ref);
    for (const auto& layer : rt.system_overrides) lua_unref(l, layer.fn_ref);
    for (const auto& wrap : rt.system_wrappers) lua_unref(l, wrap.fn_ref);
    for (const auto& rule : rt.registered_rules) lua_unref(l, rule.fn_ref);
    for (const auto& event : rt.registered_events) lua_unref(l, event.second);
    for (const auto& option : rt.option_callbacks) lua_unref(l, option.second);
    for (const auto& mod_ref : rt.require_cache) lua_unref(l, mod_ref.second);
    for (const auto& nth : rt.nth_tick_refs) lua_unref(l, nth.second);
    for (const auto& iface : rt.registered_remotes) {
        for (const auto& [_, fn_ref] : iface.methods) lua_unref(l, fn_ref);
    }
    for (const auto& cmd : rt.registered_commands) lua_unref(l, cmd.fn_ref);
    for (const auto& t : rt.timers) lua_unref(l, t.fn_ref);
    for (const auto& h : rt.game_hooks) lua_unref(l, h.fn_ref);
    auto unref_slot = [&](int& ref) {
        if (ref != LUA_NOREF) ref = lua_unref(l, ref);
    };
    unref_slot(rt.on_init_ref);
    unref_slot(rt.on_load_ref);
    unref_slot(rt.on_config_changed_ref);
    unref_slot(rt.gui_click_ref);
    unref_slot(rt.gui_value_changed_ref);
    unref_slot(rt.storage_ref);
    rt.require_cache.clear();
    rt.require_stack.clear();
    rt.nth_tick_refs.clear();
    rt.timers.clear();
    rt.game_hooks.clear();
    rt.registered_remotes.clear();
    rt.registered_commands.clear();
    rt.env_ref = lua_unref(l, rt.env_ref);
}

Expected<void, LuauError> LuauHost::Impl::CompileAndLoadChunk(StrView chunk_name, StrView source) const {
    auto res = luau_sandbox::CompileAndLoadChunk(l, chunk_name, source, quotas.max_script_bytes);
    if (!res) return std::unexpected(LuauError{std::move(res.error())});
    return {};
}

Expected<void, LuauError> LuauHost::Impl::RunLoadedChunk(StrView mod_id) {
    lua_getref(l, GetOrCreateModEnv(mod_id));
    lua_setfenv(l, -2);
    if (Invoke(mod_id, 0, 0) != 0) {
        const char* err = lua_tostring(l, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau runtime error")};
        lua_pop(l, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::CompileAndRun(StrView mod_id, StrView chunk_name, StrView source) {
    if (auto loaded = CompileAndLoadChunk(chunk_name, source); !loaded) return loaded;
    return RunLoadedChunk(mod_id);
}

// --- LuauHost public API ---

LuauHost::LuauHost(SimRuntime& runtime, LuauQuotas quotas) : m_impl(core::MakeHeapBox<Impl>(runtime, quotas)) {}
LuauHost::~LuauHost() = default;

Opt<LuauError> LuauHost::TakeRuleError() {
    auto& errors = m_impl->rule_errors;
    if (errors.empty()) return {};
    Opt<LuauError> error = std::move(errors.front());
    errors.erase(errors.begin());
    return error;
}

std::vector<LuauOption> LuauHost::Options(StrView mod_id) const {
    const auto it = m_impl->mods.find(mod_id);
    return it != m_impl->mods.end() ? it->second.options : std::vector<LuauOption>{};
}

PrototypeDb& LuauHost::Prototypes() noexcept {
    return m_impl->prototypes;
}

const PrototypeDb& LuauHost::Prototypes() const noexcept {
    return m_impl->prototypes;
}

usize LuauHost::MemoryUsed() const noexcept {
    return m_impl->bytes_allocated;
}

void LuauHost::SeedRng(u64 seed) noexcept {
    if (!m_impl->l) return;
    lua_getfield(m_impl->l, LUA_REGISTRYINDEX, kRngRegistryKey);
    if (auto* rng = static_cast<core::Xoshiro256PlusPlus*>(lua_touserdata(m_impl->l, -1))) {
        *rng = core::Xoshiro256PlusPlus(seed);
    }
    lua_pop(m_impl->l, 1);
}

const ModSettingsStore& LuauHost::Settings() const noexcept {
    return m_impl->settings;
}

void LuauHost::SetPrototypesChangedHook(PrototypeChangeHook hook) {
    m_impl->prototype_change_hook = std::move(hook);
}

const PrototypeRegistryMap& LuauHost::RegistryMap() const noexcept {
    return m_impl->registry_map;
}

void LuauHost::Impl::SyncTimerSystem() {
    const bool needed = !active_timers.empty();
    if (needed && !timer_system_registered) {
        timer_system_registered = world.Scheduler().TryRegisterSystem(
            SimPhase::Sim, kTimerSystemId,
            [this, alive = alive_token](f64 dt) {
                if (!alive->load(std::memory_order_acquire)) return;
                AdvanceTimers(dt);
            },
            0);
    } else if (!needed && timer_system_registered) {
        world.Scheduler().RetireSystem(kTimerSystemId);
        timer_system_registered = false;
    }
}

void LuauHost::Impl::AdvanceTimers(f64 dt) {
    if (!l || active_timers.empty() || !std::isfinite(dt) || dt <= 0.0) return;
    constexpr f64 kTimerEpsilon = 1e-9;

    struct DueTimer {
        Str mod_id;
        u64 id = 0u;
        f64 elapsed = 0.0;
        bool repeating = false;
    };
    std::vector<DueTimer> due;
    for (TimerEntry& entry : active_timers) {
        entry.remaining_sec -= dt;
        if (entry.remaining_sec <= kTimerEpsilon) {
            due.push_back(DueTimer{entry.mod_id, entry.id, entry.interval_sec - entry.remaining_sec, entry.repeating});
            if (entry.repeating) entry.remaining_sec = entry.interval_sec;
        }
    }

    for (const DueTimer& item : due) {
        if (!l || !alive_token->load(std::memory_order_acquire)) break;
        const auto active_it =
            std::ranges::find_if(active_timers, [&](const TimerEntry& t) { return t.id == item.id; });
        if (active_it == active_timers.end()) continue;
        const int fn_ref = active_it->fn_ref;
        lua_getref(l, fn_ref);
        if (!item.repeating) {
            active_timers.erase(active_it);
            if (const auto mit = mods.find(item.mod_id); mit != mods.end()) {
                std::erase_if(mit->second.timers, [&](const SavedTimer& t) { return t.id == item.id; });
            }
            lua_unref(l, fn_ref);
            ++timer_generation;
        }
        lua_pushnumber(l, static_cast<f64>(item.id));
        lua_pushnumber(l, item.elapsed);
        if (Invoke(item.mod_id, 2, 0, true) != 0) {
            if (lua_type(l, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("timers callback error in '") + item.mod_id + "': " + lua_tostring(l, -1));
            }
            lua_pop(l, 1);
        }
    }
    SyncTimerSystem();
}

void LuauHost::Impl::AddGameHookEntry(StrID hook_id, GameHookEntry entry) {
    auto& list = game_hooks[hook_id];
    const auto pos = std::ranges::find_if(list, [&](const GameHookEntry& existing) {
        return std::tie(existing.priority, existing.mod_order, existing.seq) >
               std::tie(entry.priority, entry.mod_order, entry.seq);
    });
    list.insert(pos, std::move(entry));
    ++game_hooks_generation;
}

std::pair<f64, bool> LuauHost::Impl::InvokeGameHookImpl(StrID hook_id, f64 value, StrView tag) {
    bool cancelled = false;
    if (!l || hook_id.empty()) return {value, cancelled};
    const auto it = game_hooks.find(hook_id);
    if (it == game_hooks.end() || it->second.empty()) return {value, cancelled};

    struct HookSnapshot {
        Str mod_id;
        u64 handle = 0u;
        int fn_ref = LUA_NOREF;
    };
    std::vector<HookSnapshot> snapshot;
    snapshot.reserve(it->second.size());
    for (const GameHookEntry& h : it->second) {
        snapshot.push_back(HookSnapshot{h.mod_id, h.handle, h.fn_ref});
    }
    const u64 gen = game_hooks_generation;
    for (const HookSnapshot& h : snapshot) {
        if (!l || !alive_token->load(std::memory_order_acquire)) break;
        if (game_hooks_generation != gen) {
            const auto cur_it = game_hooks.find(hook_id);
            if (cur_it == game_hooks.end() ||
                std::ranges::find(cur_it->second, h.handle, &GameHookEntry::handle) == cur_it->second.end()) {
                continue;
            }
        }
        const int base = lua_gettop(l);
        lua_getref(l, h.fn_ref);
        lua_pushnumber(l, value);
        PushStrView(l, tag);
        lua_pushboolean(l, cancelled ? 1 : 0);
        if (Invoke(h.mod_id, 3, 2, true) != 0) {
            if (lua_type(l, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("game_hooks callback error in '") + h.mod_id + "': " + lua_tostring(l, -1));
            }
            lua_settop(l, base);
            continue;
        }
        if (lua_type(l, -2) == LUA_TNUMBER) {
            const f64 next_val = lua_tonumber(l, -2);
            if (std::isfinite(next_val)) value = next_val;
        }
        if (lua_type(l, -1) == LUA_TBOOLEAN) {
            cancelled = (lua_toboolean(l, -1) != 0);
        }
        lua_settop(l, base);
    }
    return {value, cancelled};
}

std::pair<f64, bool> LuauHost::InvokeGameHook(StrView hook_name, f64 value, StrView tag) {
    if (hook_name.empty()) return {value, false};
    return m_impl->InvokeGameHookImpl(StrID{hook_name}, value, tag);
}

const SimulationIdentity& LuauHost::Identity() const noexcept {
    return m_impl->identity;
}

} // namespace sim
