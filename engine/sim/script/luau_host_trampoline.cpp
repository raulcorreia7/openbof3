#include <engine/core/vfs/vfs.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <utility>

namespace sim {

namespace {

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

int HostFnCall(lua_State* state, LuauHost::Impl* host, u32 slot_idx, u32 expected_gen, int argc, Opt<Str>& err_out) {
    if (host == nullptr || slot_idx >= host->host_fn_slots.size()) {
        err_out = "host function not registered";
        return -1;
    }
    const auto& slot = host->host_fn_slots[slot_idx];
    if (!slot.alive || slot.generation != expected_gen || !slot.fn) {
        err_out = "host function not registered";
        return -1;
    }
    constexpr usize kInlineHostArgs = 8u;
    core::SmallVector<LuauScalar, kInlineHostArgs> args;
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
            err_out = Str("host function '") + slot.table_name + "." + slot.fn_name +
                      "' expects nil, boolean, number, or string arguments";
            return -1;
        }
    }
    auto res = slot.fn(host->current_mod_id, Span<const LuauScalar>{args.data(), args.size()});
    if (!res) {
        err_out = res.error().empty() ? Str("host function failed") : std::move(res.error());
        return -1;
    }
    constexpr int kReturnStackHeadroom = 4;
    lua_checkstack(state, static_cast<int>(res->size()) + kReturnStackHeadroom);
    for (const auto& scalar : *res) internal::PushLuauScalar(state, scalar);
    return static_cast<int>(res->size());
}

int HostFunctionTrampoline(lua_State* state) {
    auto* host = static_cast<LuauHost::Impl*>(lua_touserdata(state, lua_upvalueindex(1)));
    const u32 slot_idx = static_cast<u32>(lua_tounsigned(state, lua_upvalueindex(2)));
    const u32 expected_gen = static_cast<u32>(lua_tounsigned(state, lua_upvalueindex(3)));
    Opt<Str> err_out;
    const int nret = HostFnCall(state, host, slot_idx, expected_gen, lua_gettop(state), err_out);
    if (nret >= 0) return nret;
    char stack_buf[internal::kLuauErrorBufBytes];
    {
        const StrView msg = err_out ? StrView{*err_out} : StrView{"host function error"};
        const usize n = msg.copy(stack_buf, sizeof(stack_buf) - 1u);
        stack_buf[n] = '\0';
    }
    err_out.reset();
    internal::RaiseLuauError(state, stack_buf);
}

void PushHostClosure(lua_State* state, LuauHost::Impl* host, u32 slot_idx, u32 generation, StrView fn_name) {
    const Str fn_debug_name{fn_name};
    lua_pushlightuserdata(state, host);
    lua_pushunsigned(state, slot_idx);
    lua_pushunsigned(state, generation);
    lua_pushcclosure(state, &HostFunctionTrampoline, fn_debug_name.c_str(), 3);
}

} // namespace

namespace internal {

int LuauSafeRequire(lua_State* l) {
    auto* host = static_cast<LuauHost::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    usize len = 0;
    const char* raw = luaL_checklstring(l, 1, &len);
    if (!LuauSafeRequireImpl(l, host, StrView{raw, len})) lua_error(l);
    return 1;
}

} // namespace internal

std::pair<u32, u32> LuauHost::Impl::EnsureHostFnSlot(StrView table_name, StrView fn_name, const LuauHostFn& fn,
                                                     bool bump_generation) {
    const Str tkey(table_name);
    const Str fkey(fn_name);
    auto& tbl_slots = host_fn_slot_index[tkey];
    if (const auto it = tbl_slots.find(fkey); it != tbl_slots.end()) {
        const u32 idx = it->second;
        HostFnSlot& slot = host_fn_slots[idx];
        if (bump_generation || !slot.alive)
            slot.generation = (slot.generation + 1u == 0u) ? 1u : (slot.generation + 1u);
        slot.fn = fn;
        slot.alive = true;
        return {idx, slot.generation};
    }
    const auto idx = static_cast<u32>(host_fn_slots.size());
    host_fn_slots.push_back(HostFnSlot{tkey, fkey, fn, 1u, true});
    tbl_slots.emplace(fkey, idx);
    return {idx, 1u};
}

void LuauHost::Impl::RetireHostFnSlot(StrView table_name, StrView fn_name) {
    const auto tit = host_fn_slot_index.find(Str(table_name));
    if (tit == host_fn_slot_index.end()) return;
    const auto fit = tit->second.find(Str(fn_name));
    if (fit == tit->second.end()) return;
    HostFnSlot& slot = host_fn_slots[fit->second];
    slot.fn = {};
    slot.alive = false;
    slot.generation = (slot.generation + 1u == 0u) ? 1u : (slot.generation + 1u);
}

void LuauHost::Impl::AttachHostTables(int env_ref) {
    if (!l || env_ref == LUA_NOREF || host_functions.empty()) return;
    lua_getref(l, env_ref);
    for (const auto& [table_name, funcs] : host_functions) {
        if (funcs.empty()) continue;
        lua_createtable(l, 0, static_cast<int>(funcs.size()));
        if (internal::IsBuiltinCapabilityNamespace(table_name)) {
            lua_getglobal(l, table_name.c_str());
            if (lua_istable(l, -1)) {
                const int src_idx = lua_gettop(l);
                const int dst_idx = src_idx - 1;
                lua_pushnil(l);
                while (lua_next(l, src_idx) != 0) {
                    lua_pushvalue(l, -2);
                    lua_insert(l, -2);
                    lua_rawset(l, dst_idx);
                }
            }
            lua_pop(l, 1);
        }
        for (const auto& [fn_name, fn] : funcs) {
            if (!fn) continue;
            const auto [slot_idx, gen] = EnsureHostFnSlot(table_name, fn_name, fn, false);
            PushHostClosure(l, this, slot_idx, gen, fn_name);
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
    const bool is_cap = internal::IsBuiltinCapabilityNamespace(tkey);
    const auto tit = host_functions.find(tkey);
    const bool present = tit != host_functions.end() && tit->second.contains(fkey);
    u32 slot_idx = 0u;
    u32 slot_gen = 0u;
    if (present) {
        if (const auto sit = host_fn_slot_index.find(tkey); sit != host_fn_slot_index.end()) {
            if (const auto fit = sit->second.find(fkey); fit != sit->second.end()) {
                slot_idx = fit->second;
                slot_gen = host_fn_slots[slot_idx].generation;
            }
        }
    }
    for (auto& [_, rt] : mods) {
        if (rt.env_ref == LUA_NOREF) continue;
        lua_getref(l, rt.env_ref);
        lua_rawgetfield(l, -1, tkey.c_str());
        if (!lua_istable(l, -1)) {
            lua_pop(l, 1);
            if (!present) {
                lua_pop(l, 1);
                continue;
            }
            constexpr int kModEnvStackIdx = -3;
            lua_createtable(l, 0, 1);
            if (is_cap) {
                lua_getglobal(l, tkey.c_str());
                if (lua_istable(l, -1)) {
                    const int src_idx = lua_gettop(l);
                    const int dst_idx = src_idx - 1;
                    lua_pushnil(l);
                    while (lua_next(l, src_idx) != 0) {
                        lua_pushvalue(l, -2);
                        lua_insert(l, -2);
                        lua_rawset(l, dst_idx);
                    }
                }
                lua_pop(l, 1);
            }
            lua_pushvalue(l, -1);
            lua_setfield(l, kModEnvStackIdx, tkey.c_str());
        } else {
            lua_setreadonly(l, -1, 0);
        }
        if (present) {
            PushHostClosure(l, this, slot_idx, slot_gen, fkey);
        } else if (is_cap) {
            lua_getglobal(l, tkey.c_str());
            if (lua_istable(l, -1)) {
                lua_rawgetfield(l, -1, fkey.c_str());
                lua_remove(l, -2);
            } else {
                lua_pop(l, 1);
                lua_pushnil(l);
            }
        } else {
            lua_pushnil(l);
        }
        lua_setfield(l, -2, fkey.c_str());
        lua_setreadonly(l, -1, 1);
        lua_pop(l, 2);
    }
}

void LuauHost::RegisterHostFunction(StrView table_name, StrView fn_name, LuauHostFn fn) {
    if (table_name.empty() || fn_name.empty()) return;
    Str tkey(table_name);
    Str fkey(fn_name);
    if (!fn) {
        if (auto it = m_impl->host_functions.find(tkey); it != m_impl->host_functions.end()) {
            it->second.erase(fkey);
            if (it->second.empty()) m_impl->host_functions.erase(it);
        }
        m_impl->RetireHostFnSlot(table_name, fn_name);
    } else {
        (void)m_impl->EnsureHostFnSlot(table_name, fn_name, fn, true);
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

} // namespace sim
