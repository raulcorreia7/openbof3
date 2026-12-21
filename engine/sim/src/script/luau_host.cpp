#include "luau_internal.hpp"

#include <algorithm>
#include <cstdlib>

namespace engine::sim {

namespace {

void* luau_quota_alloc(void* ud, void* ptr, usize osize, usize nsize) {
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

void luau_interrupt_cb(lua_State* L, int gc) {
    if (gc >= 0) return;
    auto* impl = static_cast<LuauHost::Impl*>(lua_getthreaddata(L));
    if (impl == nullptr || !impl->interrupt_armed) return;
    if (++impl->interrupt_ticks > impl->quotas.max_interrupt_ticks) {
        luaL_error(L, "luau instruction quota exceeded");
    }
}

int luau_safe_require(lua_State* L) {
    usize len = 0;
    const char* raw = luaL_checklstring(L, 1, &len);
    const StrView path{raw, len};
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.contains("..") || path.contains(':')) {
        luaL_error(L, "sandbox: blocked unsafe require path");
    }
    luaL_error(L, "sandbox: module not found");
}

Expected<void, LuauError> check_script_size(StrView label, StrView source, usize max_bytes) {
    if (source.size() <= max_bytes) return {};
    return std::unexpected(LuauError{Str(label) + ": script too large"});
}

} // namespace

LuauHost::Impl::Impl(SimWorld& w, LuauQuotas q) : world(w), quotas(q) {
    L = lua_newstate(&luau_quota_alloc, this);
    if (L == nullptr) {
        return;
    }
    lua_setthreaddata(L, this);
    lua_callbacks(L)->interrupt = &luau_interrupt_cb;

    luaL_openlibs(L);

    // Strip any unsafe or host-escaping globals before sandboxing.
    for (const char* blocked : {"os", "io", "dofile", "loadfile", "load", "loadstring", "collectgarbage", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, blocked);
    }

    // Install capability-gated safe require that rejects path traversal.
    lua_pushcfunction(L, &luau_safe_require, "require");
    lua_setglobal(L, "require");

    register_luau_ecs_bridge(L, this);
    register_luau_mod_bridge(L, this);
    register_luau_callbacks(L, this);

    // Freeze shared globals and protect metatables.
    luaL_sandbox(L);
}

LuauHost::Impl::~Impl() {
    if (alive_token) {
        alive_token->store(false, std::memory_order_release);
    }
    clear_controls();
    if (L != nullptr) {
        lua_close(L);
        L = nullptr;
    }
}

void LuauHost::Impl::clear_controls() {
    event_bridge.reset();
    for (auto& [mod_id, rt] : mods) {
        detach_mod_hooks(mod_id, rt);
        unref_mod_runtime(rt);
    }
    event_handlers.clear();
    mods.clear();
    rule_errors.clear();
}

u64 LuauHost::Impl::system_order_for(ModRuntime& rt) noexcept {
    if (rt.system_order == 0) {
        rt.system_order = next_system_order++;
        if (next_system_order == 0) next_system_order = 1;
    }
    return rt.system_order;
}

void LuauHost::Impl::add_event_handler(StrId event_id, EventHandlerRef handler) {
    auto& list = event_handlers[event_id];
    const auto pos = std::ranges::find_if(list, [&](const EventHandlerRef& existing) {
        return existing.mod_order > handler.mod_order ||
               (existing.mod_order == handler.mod_order && existing.seq > handler.seq);
    });
    list.insert(pos, std::move(handler));
}

void LuauHost::Impl::detach_mod_hooks(StrView mod_id, const ModRuntime& rt) {
    const StrId owner{mod_id};
    for (const SavedSystemOverride& override : rt.system_overrides) {
        world.scheduler().retire_override(override.id, owner);
    }
    for (const SavedSystem& sys : rt.registered_systems) {
        world.scheduler().retire_system(sys.id);
    }

    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.rules().find<LuauRuleContext>(rule.pipe_id)) {
            (void)pipe->detach_rule(rule.owner, rule.rule_id);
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

void LuauHost::Impl::attach_mod_hooks(StrView mod_id, ModRuntime& rt) {
    std::vector<StrId> failed_base;
    for (const SavedSystem& sys : rt.registered_systems) {
        if (!world.scheduler().try_register_system(sys.phase, sys.id, sys.fn, sys.priority)) {
            failed_base.push_back(sys.id);
        }
    }

    if (!rt.system_overrides.empty()) {
        const StrId owner{mod_id};
        const u64 order = system_order_for(rt);
        for (const SavedSystemOverride& override : rt.system_overrides) {
            const bool blocked = std::ranges::find(failed_base, override.id) != failed_base.end();
            if (blocked) continue;
            (void)world.scheduler().restore_override(override.id, owner, order, override.replacement, override.enabled);
        }
    }

    for (const SavedRule& rule : rt.registered_rules) {
        auto* pipe = world.rules().try_get_or_create<LuauRuleContext>(rule.pipe_id);
        if (pipe == nullptr) continue;
        pipe->add_rule(rule.owner, rule.rule_id, rule.stage, rule.priority, rule.fn);
    }

    if (!rt.registered_events.empty()) {
        connect_events();
        const Str mod_key(mod_id);
        const u64 order = system_order_for(rt);
        u64 seq = 0;
        for (const auto& [event_id, fn_ref] : rt.registered_events) {
            add_event_handler(event_id, EventHandlerRef{mod_key, fn_ref, order, seq++});
        }
    }
}

void LuauHost::Impl::unref_mod_runtime(ModRuntime& rt) const {
    if (!L) return;
    for (const auto& system : rt.registered_systems) lua_unref(L, system.fn_ref);
    for (const auto& layer : rt.system_overrides) lua_unref(L, layer.fn_ref);
    for (const auto& rule : rt.registered_rules) lua_unref(L, rule.fn_ref);
    for (const auto& event : rt.registered_events) lua_unref(L, event.second);
    for (const auto& option : rt.option_callbacks) lua_unref(L, option.second);
    rt.env_ref = lua_unref(L, rt.env_ref);
}

Expected<void, LuauError> LuauHost::Impl::compile_and_load_chunk(StrView chunk_name, StrView source) const {
    if (L == nullptr) {
        return std::unexpected(LuauError{"Luau VM not initialized"});
    }

    if (auto size = check_script_size(chunk_name, source, quotas.max_script_bytes); !size) return size;
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;

    usize bytecode_size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &opts, &bytecode_size);
    if (bytecode == nullptr) {
        return std::unexpected(LuauError{"luau_compile returned null"});
    }

    const Str cname = "@" + Str(chunk_name);
    const int load_rc = luau_load(L, cname.c_str(), bytecode, bytecode_size, 0);
    std::free(bytecode);

    if (load_rc != 0) {
        const char* err = lua_tostring(L, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau load error")};
        lua_pop(L, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::run_loaded_chunk(StrView mod_id) {
    const int env_ref = get_or_create_mod_env(mod_id);
    lua_getref(L, env_ref);
    lua_setfenv(L, -2);

    if (invoke(mod_id, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau runtime error")};
        lua_pop(L, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::compile_and_run(StrView mod_id, StrView chunk_name, StrView source) {
    if (auto loaded = compile_and_load_chunk(chunk_name, source); !loaded) {
        return loaded;
    }
    return run_loaded_chunk(mod_id);
}

// --- LuauHost public API ---

LuauHost::LuauHost(SimWorld& world, LuauQuotas quotas) : impl_(std::make_unique<Impl>(world, quotas)) {}

LuauHost::~LuauHost() = default;

Opt<LuauError> LuauHost::take_rule_error() {
    auto& errors = impl_->rule_errors;
    if (errors.empty()) return {};
    Opt<LuauError> error = std::move(errors.front());
    errors.erase(errors.begin());
    return error;
}

std::vector<LuauOption> LuauHost::options(StrView mod_id) const {
    const auto it = impl_->mods.find(mod_id);
    if (it == impl_->mods.end()) return {};
    return it->second.options;
}

PrototypeDb& LuauHost::prototypes() noexcept {
    return impl_->prototypes;
}

const PrototypeDb& LuauHost::prototypes() const noexcept {
    return impl_->prototypes;
}

usize LuauHost::memory_used() const noexcept {
    return impl_->bytes_allocated;
}

} // namespace engine::sim
