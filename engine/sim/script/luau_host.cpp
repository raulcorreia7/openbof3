#include <engine/core/io/vfs.hpp>
#include <engine/core/log.hpp>

#include "luau_callbacks_internal.hpp"
#include "luau_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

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

bool IsUnsafeRequirePath(StrView path) noexcept {
    return path.empty() || path.front() == '/' || path.front() == '\\' || path.contains("..") || path.contains(':') ||
           path.contains('\0');
}

Str NormalizeRequireKey(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '.' || ch == '\\') {
            out.push_back('/');
        } else {
            out.push_back(ch);
        }
    }
    constexpr StrView kLuauSuffix = "/luau";
    if (out.ends_with(kLuauSuffix)) {
        out.resize(out.size() - kLuauSuffix.size());
    }
    return out;
}

Opt<Str> ReadRequireSource(const io::Mount& mount, StrView normalized, usize max_bytes) {
    const Str direct = Str(normalized) + ".luau";
    if (auto src = io::ReadText(mount, direct, max_bytes)) return std::move(*src);
    const Str scripts_path = "scripts/" + direct;
    if (auto src = io::ReadText(mount, scripts_path, max_bytes)) return std::move(*src);
    return std::nullopt;
}

bool PushRequireError(lua_State* l, StrView message) {
    luaL_where(l, 1);
    lua_pushlstring(l, message.data(), message.size());
    lua_concat(l, 2);
    return false;
}

bool LuauSafeRequireImpl(lua_State* l, LuauHost::Impl* host, StrView path) {
    if (IsUnsafeRequirePath(path)) {
        return PushRequireError(l, "sandbox: blocked unsafe require path");
    }
    if (host == nullptr || host->current_mod_id.empty()) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const auto mount_it = host->mod_mounts.find(host->current_mod_id);
    if (mount_it == host->mod_mounts.end() || !mount_it->second) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const Str key = NormalizeRequireKey(path);
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    if (const auto cached = rt.require_cache.find(key); cached != rt.require_cache.end()) {
        lua_getref(l, cached->second);
        return true;
    }
    if (std::ranges::find(rt.require_stack, key) != rt.require_stack.end()) {
        return PushRequireError(l, "sandbox: require cycle detected");
    }
    auto source = ReadRequireSource(*mount_it->second, key, host->quotas.max_script_bytes);
    if (!source) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const Str chunk_name = Str(host->current_mod_id) + "/" + key + ".luau";
    auto loaded = host->CompileAndLoadChunk(chunk_name, *source);
    if (!loaded) {
        return PushRequireError(l, loaded.error().message);
    }
    const int env_ref = host->GetOrCreateModEnv(host->current_mod_id);
    lua_getref(l, env_ref);
    lua_setfenv(l, -2);
    rt.require_stack.push_back(key);
    const int rc = host->Invoke(host->current_mod_id, 0, 1);
    rt.require_stack.pop_back();
    if (rc != 0) {
        return false;
    }
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        lua_pushboolean(l, 1);
    }
    const int ref = lua_ref(l, -1);
    rt.require_cache.insert_or_assign(key, ref);
    return true;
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

Expected<void, LuauError> CheckScriptSize(StrView label, StrView source, usize max_bytes) {
    if (source.size() <= max_bytes) return {};
    return std::unexpected(LuauError{Str(label) + ": script too large"});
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
        detail::PushLuauScalar(state, scalar);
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

    // Install capability-gated safe require that resolves intra-pack VFS modules and rejects traversal/cycles.
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &LuauSafeRequire, "require", 1);
    lua_setglobal(l, "require");

    RegisterLuauEcsBridge(l, this);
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
    for (auto& [mod_id, rt] : mods) {
        DetachModHooks(mod_id, rt);
        UnrefModRuntime(rt);
    }
    event_handlers.clear();
    system_wrappers.clear();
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
    for (const SavedSystem& sys : rt.registered_systems) {
        wrapped_systems.erase(sys.id);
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

    for (const SavedPriorityOverride& prio : rt.priority_overrides) {
        (void)world.Scheduler().SetPriority(prio.id, prio.priority);
    }

    if (!rt.system_wrappers.empty()) {
        const Str mod_key(mod_id);
        for (const SavedSystemWrapper& wrap : rt.system_wrappers) {
            AddSystemWrapper(wrap.id, SystemWrapperRef{mod_key, wrap.fn_ref, wrap.mod_order, wrap.seq});
            (void)EnsureTrampoline(wrap.id);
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
    rt.require_cache.clear();
    rt.require_stack.clear();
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

} // namespace sim
