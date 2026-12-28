#include <engine/core/log/log.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "luau_callbacks_internal.hpp"
#include "luau_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

namespace sim {

namespace {

constexpr StrID kNthTickSystemId{"__luau_nth_tick__"};
constexpr cstr kRngRegistryKey = "__luau_rng_state__";

bool LuauSafeRequireImpl(lua_State* l, LuauHost::Impl* host, StrView path) {
    if (host == nullptr || host->current_mod_id.empty()) {
        return luau_sandbox::PushLuaErrorMessage(l, "sandbox: module not found");
    }
    const auto mount_it = host->mod_mounts.find(host->current_mod_id);
    if (mount_it == host->mod_mounts.end() || !mount_it->second) {
        return luau_sandbox::PushLuaErrorMessage(l, "sandbox: module not found");
    }
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const luau_sandbox::SafeRequireContext ctx{
        .mod_id = host->current_mod_id,
        .mount = mount_it->second.get(),
        .max_script_bytes = host->quotas.max_script_bytes,
        .require_cache = &rt.require_cache,
        .require_stack = &rt.require_stack,
        .get_or_create_env = [](void* u,
                                StrView mod_id) { return static_cast<LuauHost::Impl*>(u)->GetOrCreateModEnv(mod_id); },
        .invoke = [](void* u, StrView mod_id, int nargs,
                     int nresults) { return static_cast<LuauHost::Impl*>(u)->Invoke(mod_id, nargs, nresults); },
        .user = host,
    };
    return luau_sandbox::ExecuteSafeRequire(l, ctx, path);
}

int LuauSafeRequire(lua_State* l) {
    auto* host = static_cast<LuauHost::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    usize len = 0;
    const char* raw = luaL_checklstring(l, 1, &len);
    const StrView path{raw, len};
    if (!LuauSafeRequireImpl(l, host, path)) {
        lua_error(l);
    }
    return 1;
}

int HostFnCall(lua_State* state, LuauHost::Impl* host, StrView table_name, StrView fn_name, int argc,
               Opt<Str>& err_out) {
    const auto tbl_it = host->host_functions.find(Str(table_name));
    if (tbl_it == host->host_functions.end()) {
        err_out = "host table not registered";
        return -1;
    }
    const auto fn_it = tbl_it->second.find(Str(fn_name));
    if (fn_it == tbl_it->second.end() || !fn_it->second) {
        err_out = "host function not registered";
        return -1;
    }
    std::vector<LuauScalar> args;
    args.reserve(static_cast<usize>(argc));
    for (int i = 1; i <= argc; ++i) {
        const int t = lua_type(state, i);
        if (t == LUA_TNIL || t == LUA_TNONE) {
            args.emplace_back(std::monostate{});
        } else if (t == LUA_TBOOLEAN) {
            args.emplace_back(lua_toboolean(state, i) != 0);
        } else if (t == LUA_TNUMBER) {
            args.emplace_back(lua_tonumber(state, i));
        } else if (t == LUA_TSTRING) {
            usize len = 0;
            const char* raw = lua_tolstring(state, i, &len);
            args.emplace_back(Str{raw, len});
        } else {
            err_out = Str("host function '") + Str(table_name) + "." + Str(fn_name) +
                      "' expects nil, boolean, number, or string arguments";
            return -1;
        }
    }
    auto res = fn_it->second(host->current_mod_id, args);
    if (!res) {
        err_out = res.error().empty() ? Str("host function failed") : std::move(res.error());
        return -1;
    }
    constexpr int kReturnStackHeadroom = 4;
    lua_checkstack(state, static_cast<int>(res->size()) + kReturnStackHeadroom);
    for (const auto& scalar : *res) {
        internal::PushLuauScalar(state, scalar);
    }
    return static_cast<int>(res->size());
}

int HostFunctionTrampoline(lua_State* state) {
    auto* host = static_cast<LuauHost::Impl*>(lua_touserdata(state, lua_upvalueindex(1)));
    constexpr int kUpvalueTableIndex = 2;
    constexpr int kUpvalueFnIndex = 3;
    constexpr usize kErrorBufBytes = 512u;
    usize tlen = 0;
    const char* tname = lua_tolstring(state, lua_upvalueindex(kUpvalueTableIndex), &tlen);
    usize flen = 0;
    const char* fname = lua_tolstring(state, lua_upvalueindex(kUpvalueFnIndex), &flen);
    const int argc = lua_gettop(state);
    Opt<Str> err_out;
    const int nret = HostFnCall(state, host, StrView{tname, tlen}, StrView{fname, flen}, argc, err_out);
    if (nret >= 0) return nret;
    char stack_buf[kErrorBufBytes];
    {
        const Str msg = err_out ? *err_out : Str("host function error");
        const usize copy_len = std::min(msg.size(), sizeof(stack_buf) - 1);
        std::copy_n(msg.data(), copy_len, stack_buf);
        stack_buf[copy_len] = '\0';
    }
    err_out.reset();
    luaL_error(state, "%s", stack_buf);
}

void PushHostClosure(lua_State* state, LuauHost::Impl* host, StrView table_name, StrView fn_name) {
    constexpr int kUpvalueCount = 3;
    const Str fn_debug_name{fn_name};
    lua_pushlightuserdata(state, host);
    lua_pushlstring(state, table_name.data(), table_name.size());
    lua_pushlstring(state, fn_name.data(), fn_name.size());
    lua_pushcclosure(state, &HostFunctionTrampoline, fn_debug_name.c_str(), kUpvalueCount);
}

} // namespace

LuauHost::Impl::Impl(SimRuntime& w, LuauQuotas q) : QuotaState{q}, world(w) {
    l = luau_sandbox::CreateSandboxedState(*this, &LuauSafeRequire, this);
    if (l == nullptr) {
        return;
    }

    RegisterLuauModBridge(l, this);
    RegisterLuauCallbacks(l, this);

    // Freeze shared globals and protect metatables.
    luaL_sandbox(l);
}

LuauHost::Impl::~Impl() {
    try {
        if (alive_token) {
            alive_token->store(false, std::memory_order_release);
        }
        ClearControls();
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
    remote_interfaces.clear();
    commands.clear();
    gui_tree.ClearAll();
    const StrID wrap_owner{"__luau_wrap__"};
    for (const auto& [sys_id, _] : wrap_override_systems) {
        world.Scheduler().RetireOverride(sys_id, wrap_owner);
    }
    wrap_override_systems.clear();
    for (const auto& [sys_id, orig_prio] : base_system_priorities) {
        (void)world.Scheduler().SetPriority(sys_id, orig_prio);
    }
    base_system_priorities.clear();
    for (auto& [mod_id, rt] : mods) {
        DetachModHooks(mod_id, rt);
        UnrefModRuntime(rt);
    }
    event_handlers.clear();
    system_wrappers.clear();
    mods.clear();
    rule_errors.clear();
}

void LuauHost::Impl::SyncNthTickSystem() {
    const bool needed = !nth_tick_handlers.empty();
    if (needed && !nth_tick_system_registered) {
        const bool ok = world.Scheduler().TryRegisterSystem(
            SimPhase::Sim, kNthTickSystemId,
            [this, alive = alive_token](f64) {
                if (!alive->load(std::memory_order_acquire)) return;
                ++current_tick;
                DispatchNthTick(current_tick);
            },
            0);
        nth_tick_system_registered = ok;
    } else if (!needed && nth_tick_system_registered) {
        world.Scheduler().RetireSystem(kNthTickSystemId);
        nth_tick_system_registered = false;
    }
}

void LuauHost::Impl::DispatchNthTick(u64 tick) {
    if (!l || nth_tick_handlers.empty()) return;
    const auto snapshot = nth_tick_handlers;
    for (const NthTickHandlerRef& h : snapshot) {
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
    }
}

void LuauHost::Impl::RecomputeIdentity() {
    std::vector<PackIdentityEntry> entries;
    entries.reserve(active_pack_digests.size());
    for (const auto& [id, digest] : active_pack_digests) {
        entries.push_back(PackIdentityEntry{id, digest});
    }
    identity = ComputeSimulationIdentity(entries, settings.CanonicalStartupBytes(),
                                         settings.CanonicalRuntimeGlobalBytes(), registry_map.CanonicalBytes());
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
}

void LuauHost::Impl::DetachModHooks(StrView mod_id, const ModRuntime& rt) {
    const StrID owner{mod_id};
    const StrID wrap_owner{"__luau_wrap__"};
    for (auto it = system_wrappers.begin(); it != system_wrappers.end();) {
        std::erase_if(it->second, [mod_id](const SystemWrapperRef& w) { return w.mod_id == mod_id; });
        if (it->second.empty()) {
            it = system_wrappers.erase(it);
        } else {
            ++it;
        }
    }
    for (const SavedSystemOverride& override : rt.system_overrides) {
        world.Scheduler().RetireOverride(override.id, owner);
    }
    for (const SavedSystemWrapper& wrap : rt.system_wrappers) {
        SyncWrapOverride(wrap.id, mod_id);
    }
    for (const SavedSystemOverride& override : rt.system_overrides) {
        SyncWrapOverride(override.id, mod_id);
    }
    for (const SavedPriorityOverride& prio : rt.priority_overrides) {
        SyncSystemPriority(prio.id, mod_id);
    }
    for (const SavedSystem& sys : rt.registered_systems) {
        wrapped_systems.erase(sys.id);
        if (wrap_override_systems.erase(sys.id) > 0u) {
            world.Scheduler().RetireOverride(sys.id, wrap_owner);
        }
        base_system_priorities.erase(sys.id);
        world.Scheduler().RetireSystem(sys.id);
    }

    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.Rules().find<LuauRuleContext>(rule.pipe_id)) {
            (void)pipe->DetachRule(rule.owner, rule.rule_id);
        }
    }

    for (auto it = event_handlers.begin(); it != event_handlers.end();) {
        std::erase_if(it->second, [mod_id](const EventHandlerRef& h) { return h.mod_id == mod_id; });
        if (it->second.empty()) {
            it = event_handlers.erase(it);
        } else {
            ++it;
        }
    }
    std::erase_if(nth_tick_handlers, [mod_id](const NthTickHandlerRef& h) { return h.mod_id == mod_id; });
    SyncNthTickSystem();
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
            const bool blocked = std::ranges::find(failed_base, override.id) != failed_base.end();
            if (blocked) continue;
            (void)world.Scheduler().RestoreOverride(override.id, owner, order, override.replacement, override.enabled);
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
        if (std::ranges::find(failed_base, sys.id) != failed_base.end()) continue;
        SyncWrapOverride(sys.id);
        SyncSystemPriority(sys.id);
    }
    for (const SavedSystemOverride& override : rt.system_overrides) {
        if (std::ranges::find(failed_base, override.id) != failed_base.end()) continue;
        SyncWrapOverride(override.id);
    }
    for (const SavedSystemWrapper& wrap : rt.system_wrappers) {
        SyncWrapOverride(wrap.id);
    }
    for (const SavedPriorityOverride& prio : rt.priority_overrides) {
        SyncSystemPriority(prio.id);
    }

    for (const SavedRule& rule : rt.registered_rules) {
        auto* pipe = world.Rules().TryGetOrCreate<LuauRuleContext>(rule.pipe_id);
        if (pipe == nullptr) continue;
        pipe->AddRule(rule.owner, rule.rule_id, rule.stage, rule.priority, rule.fn);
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
        SyncNthTickSystem();
    }
}

void LuauHost::Impl::AttachHostTables(int env_ref) {
    if (!l || env_ref == LUA_NOREF || host_functions.empty()) return;
    lua_getref(l, env_ref);
    for (const auto& [table_name, funcs] : host_functions) {
        if (funcs.empty()) continue;
        lua_createtable(l, 0, static_cast<int>(funcs.size()));
        for (const auto& [fn_name, fn] : funcs) {
            if (!fn) continue;
            PushHostClosure(l, this, table_name, fn_name);
            lua_setfield(l, -2, fn_name.c_str());
        }
        lua_setreadonly(l, -1, 1);
        lua_setfield(l, -2, table_name.c_str());
    }
    lua_pop(l, 1);
}

void LuauHost::Impl::InstallHostFunction(StrView table_name, StrView fn_name) {
    if (!l) return;
    const Str tkey(table_name);
    const Str fkey(fn_name);
    const auto tit = host_functions.find(tkey);
    const bool present = tit != host_functions.end() && tit->second.contains(fkey);
    for (auto& [_, rt] : mods) {
        if (rt.env_ref == LUA_NOREF) continue;
        lua_getref(l, rt.env_ref);
        lua_getfield(l, -1, tkey.c_str());
        if (!lua_istable(l, -1)) {
            lua_pop(l, 1);
            if (!present) {
                lua_pop(l, 1);
                continue;
            }
            lua_createtable(l, 0, 1);
            lua_pushvalue(l, -1);
            constexpr int kParentEnvIdx = -3;
            lua_setfield(l, kParentEnvIdx, tkey.c_str());
        } else {
            lua_setreadonly(l, -1, 0);
        }
        if (present) {
            PushHostClosure(l, this, tkey, fkey);
        } else {
            lua_pushnil(l);
        }
        lua_setfield(l, -2, fkey.c_str());
        lua_setreadonly(l, -1, 1);
        lua_pop(l, 2);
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
    if (rt.on_init_ref != LUA_NOREF) rt.on_init_ref = lua_unref(l, rt.on_init_ref);
    if (rt.on_load_ref != LUA_NOREF) rt.on_load_ref = lua_unref(l, rt.on_load_ref);
    if (rt.on_config_changed_ref != LUA_NOREF) rt.on_config_changed_ref = lua_unref(l, rt.on_config_changed_ref);
    if (rt.gui_click_ref != LUA_NOREF) rt.gui_click_ref = lua_unref(l, rt.gui_click_ref);
    if (rt.gui_value_changed_ref != LUA_NOREF) rt.gui_value_changed_ref = lua_unref(l, rt.gui_value_changed_ref);
    if (rt.storage_ref != LUA_NOREF) rt.storage_ref = lua_unref(l, rt.storage_ref);
    rt.require_cache.clear();
    rt.require_stack.clear();
    rt.nth_tick_refs.clear();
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
    const int env_ref = GetOrCreateModEnv(mod_id);
    lua_getref(l, env_ref);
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
    if (auto loaded = CompileAndLoadChunk(chunk_name, source); !loaded) {
        return loaded;
    }
    return RunLoadedChunk(mod_id);
}

// --- LuauHost public API ---

LuauHost::LuauHost(SimRuntime& runtime, LuauQuotas quotas) : m_impl(core::MakeHeapBox<Impl>(runtime, quotas)) {}

LuauHost::~LuauHost() = default;

void LuauHost::RegisterHostFunction(StrView table_name, StrView fn_name, LuauHostFn fn) {
    if (table_name.empty() || fn_name.empty()) return;
    Str tkey(table_name);
    Str fkey(fn_name);
    if (!fn) {
        if (auto it = m_impl->host_functions.find(tkey); it != m_impl->host_functions.end()) {
            it->second.erase(fkey);
            if (it->second.empty()) m_impl->host_functions.erase(it);
        }
    } else {
        m_impl->host_functions[tkey][fkey] = std::move(fn);
    }
    m_impl->InstallHostFunction(table_name, fn_name);
}

void LuauHost::SetModMount(StrView mod_id, std::shared_ptr<const io::Mount> mount) {
    if (mod_id.empty()) return;
    if (!mount) {
        m_impl->mod_mounts.erase(Str(mod_id));
        return;
    }
    m_impl->mod_mounts.insert_or_assign(Str(mod_id), std::move(mount));
}

Opt<LuauError> LuauHost::TakeRuleError() {
    auto& errors = m_impl->rule_errors;
    if (errors.empty()) return {};
    Opt<LuauError> error = std::move(errors.front());
    errors.erase(errors.begin());
    return error;
}

std::vector<LuauOption> LuauHost::Options(StrView mod_id) const {
    const auto it = m_impl->mods.find(mod_id);
    if (it == m_impl->mods.end()) return {};
    return it->second.options;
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

const PrototypeRegistryMap& LuauHost::RegistryMap() const noexcept {
    return m_impl->registry_map;
}

const SimulationIdentity& LuauHost::Identity() const noexcept {
    return m_impl->identity;
}

} // namespace sim
