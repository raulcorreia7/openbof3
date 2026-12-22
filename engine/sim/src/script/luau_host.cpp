#include "luau_internal.hpp"

#include <algorithm>
#include <cstdlib>

namespace sim {

namespace {

void* LuauQuotaAlloc(void* ud, void* ptr, usize osize, usize nsize) {
    auto* impl = static_cast<LuauHost::Impl*>(ud);
    if (nsize == 0) {
        if (ptr != nullptr) {
            if (impl->bytes_allocated >= osize) {
                impl->bytes_allocated -= osize;
            } else {
                impl->bytes_allocated = 0;
            }
            std::free(ptr);
        }
        return nullptr;
    }

    const usize old_bytes = ptr != nullptr ? osize : 0u;
    if (nsize > old_bytes) {
        const usize delta = nsize - old_bytes;
        if (delta > impl->quotas.max_memory_bytes || impl->bytes_allocated > impl->quotas.max_memory_bytes - delta) {
            return nullptr;
        }
    }

    void* mem = std::realloc(ptr, nsize);
    if (mem == nullptr) return nullptr;

    if (nsize >= old_bytes) {
        impl->bytes_allocated += (nsize - old_bytes);
    } else {
        const usize shrink = old_bytes - nsize;
        impl->bytes_allocated = impl->bytes_allocated >= shrink ? (impl->bytes_allocated - shrink) : 0u;
    }
    return mem;
}

void LuauInterruptCb(lua_State* l, int gc) {
    if (gc >= 0) return;
    auto* impl = static_cast<LuauHost::Impl*>(lua_getthreaddata(l));
    if (impl == nullptr || !impl->interrupt_armed) return;
    if (++impl->interrupt_ticks > impl->quotas.max_interrupt_ticks) {
        luaL_error(l, "luau instruction quota exceeded");
    }
}

int LuauSafeRequire(lua_State* l) {
    usize len = 0;
    const char* raw = luaL_checklstring(l, 1, &len);
    const StrView path{raw, len};
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.contains("..") || path.contains(':')) {
        luaL_error(l, "sandbox: blocked unsafe require path");
    }
    luaL_error(l, "sandbox: module not found");
}

Expected<void, LuauError> CheckScriptSize(StrView label, StrView source, usize max_bytes) {
    if (source.size() <= max_bytes) return {};
    return std::unexpected(LuauError{Str(label) + ": script too large"});
}

} // namespace

LuauHost::Impl::Impl(SimWorld& w, LuauQuotas q) : world(w), quotas(q) {
    l = lua_newstate(&LuauQuotaAlloc, this);
    if (l == nullptr) {
        return;
    }
    lua_setthreaddata(l, this);
    lua_callbacks(l)->interrupt = &LuauInterruptCb;

    luaL_openlibs(l);

    // Strip any unsafe or host-escaping globals before sandboxing.
    for (const char* blocked : {"os", "io", "dofile", "loadfile", "load", "loadstring", "collectgarbage", "debug"}) {
        lua_pushnil(l);
        lua_setglobal(l, blocked);
    }

    // Install capability-gated safe require that rejects path traversal.
    lua_pushcfunction(l, &LuauSafeRequire, "require");
    lua_setglobal(l, "require");

    RegisterLuauEcsBridge(l, this);
    RegisterLuauModBridge(l, this);
    RegisterLuauCallbacks(l, this);

    // Freeze shared globals and protect metatables.
    luaL_sandbox(l);
}

LuauHost::Impl::~Impl() {
    if (alive_token) {
        alive_token->store(false, std::memory_order_release);
    }
    ClearControls();
    if (l != nullptr) {
        lua_close(l);
        l = nullptr;
    }
}

void LuauHost::Impl::ClearControls() {
    event_bridge.Reset();
    for (auto& [mod_id, rt] : mods) {
        DetachModHooks(mod_id, rt);
        UnrefModRuntime(rt);
    }
    event_handlers.clear();
    mods.clear();
    rule_errors.clear();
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
    for (const SavedSystemOverride& override : rt.system_overrides) {
        world.Scheduler().RetireOverride(override.id, owner);
    }
    for (const SavedSystem& sys : rt.registered_systems) {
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
}

void LuauHost::Impl::AttachModHooks(StrView mod_id, ModRuntime& rt) {
    std::vector<StrID> failed_base;
    for (const SavedSystem& sys : rt.registered_systems) {
        if (!world.Scheduler().TryRegisterSystem(sys.phase, sys.id, sys.fn, sys.priority)) {
            failed_base.push_back(sys.id);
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
}

void LuauHost::Impl::UnrefModRuntime(ModRuntime& rt) const {
    if (!l) return;
    for (const auto& system : rt.registered_systems) lua_unref(l, system.fn_ref);
    for (const auto& layer : rt.system_overrides) lua_unref(l, layer.fn_ref);
    for (const auto& rule : rt.registered_rules) lua_unref(l, rule.fn_ref);
    for (const auto& event : rt.registered_events) lua_unref(l, event.second);
    for (const auto& option : rt.option_callbacks) lua_unref(l, option.second);
    rt.env_ref = lua_unref(l, rt.env_ref);
}

Expected<void, LuauError> LuauHost::Impl::CompileAndLoadChunk(StrView chunk_name, StrView source) const {
    if (l == nullptr) {
        return std::unexpected(LuauError{"Luau VM not initialized"});
    }

    if (auto size = CheckScriptSize(chunk_name, source, quotas.max_script_bytes); !size) return size;
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;

    usize bytecode_size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &opts, &bytecode_size);
    if (bytecode == nullptr) {
        return std::unexpected(LuauError{"luau_compile returned null"});
    }

    const Str cname = "@" + Str(chunk_name);
    const int load_rc = luau_load(l, cname.c_str(), bytecode, bytecode_size, 0);
    std::free(bytecode);

    if (load_rc != 0) {
        const char* err = lua_tostring(l, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau load error")};
        lua_pop(l, 1);
        return std::unexpected(std::move(out));
    }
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

LuauHost::LuauHost(SimWorld& world, LuauQuotas quotas) : m_impl(std::make_unique<Impl>(world, quotas)) {}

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

} // namespace sim
