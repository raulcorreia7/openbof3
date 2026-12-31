#include <engine/core/raii/scope_exit.hpp>

#include "luau_values.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <vector>

namespace sim {
namespace {

using Host = LuauHost::Impl;

constexpr u32 kMaxRemoteCallDepth = 64u;
constexpr u32 kMaxMarshalDepth = 256u;
constexpr int kLuaTableRawSetIdx = -3;
constexpr int kLuaStackHeadroom = 6;

bool MarshalRemoteValue(lua_State* src, int src_idx, lua_State* dst, u32 depth,
                        ankerl::unordered_dense::set<const void*>& ancestors, Str& err) {
    if (depth > kMaxMarshalDepth) {
        err = "remote.call marshaling exceeded safety table depth (256)";
        return false;
    }
    const int abs_idx = src_idx < 0 ? (lua_gettop(src) + src_idx + 1) : src_idx;
    const int vt = lua_type(src, abs_idx);
    if (!lua_checkstack(src, kLuaStackHeadroom) || !lua_checkstack(dst, kLuaStackHeadroom)) {
        err = "remote.call stack limit exceeded";
        return false;
    }
    if (vt == LUA_TNIL) {
        lua_pushnil(dst);
        return true;
    }
    if (vt == LUA_TBOOLEAN) {
        lua_pushboolean(dst, lua_toboolean(src, abs_idx));
        return true;
    }
    if (vt == LUA_TSTRING) {
        usize len = 0u;
        const char* raw = lua_tolstring(src, abs_idx, &len);
        lua_pushlstring(dst, raw != nullptr ? raw : "", len);
        return true;
    }
    if (vt == LUA_TNUMBER) {
        const f64 n = lua_tonumber(src, abs_idx);
        if (!std::isfinite(n)) {
            err = "remote.call numbers must be finite";
            return false;
        }
        lua_pushnumber(dst, n);
        return true;
    }
    if (vt != LUA_TTABLE) {
        err = Str("remote.call only marshals primitives and plain tables, got ") + lua_typename(src, vt);
        return false;
    }
    const void* ptr = lua_topointer(src, abs_idx);
    if (!ancestors.insert(ptr).second) {
        err = "remote.call cannot marshal cyclic tables";
        return false;
    }
    auto guard = core::raii::MakeScopeExit([&] { ancestors.erase(ptr); });
    const int dst_entry = lua_gettop(dst);
    lua_newtable(dst);
    const int dst_idx = lua_gettop(dst);
    lua_pushnil(src);
    while (lua_next(src, abs_idx) != 0) {
        const int val_idx = lua_gettop(src);
        const int key_idx = val_idx - 1;
        const int kt = lua_type(src, key_idx);
        if (kt == LUA_TSTRING) {
            usize klen = 0u;
            const char* kraw = lua_tolstring(src, key_idx, &klen);
            lua_pushlstring(dst, kraw != nullptr ? kraw : "", klen);
        } else if (kt == LUA_TNUMBER) {
            const f64 kn = lua_tonumber(src, key_idx);
            if (!std::isfinite(kn)) {
                if (src != dst) lua_pop(src, 2);
                lua_settop(dst, dst_entry);
                err = "remote.call numeric keys must be finite";
                return false;
            }
            lua_pushnumber(dst, kn);
        } else {
            if (src != dst) lua_pop(src, 2);
            lua_settop(dst, dst_entry);
            err = "remote.call table keys must be strings or finite numbers";
            return false;
        }
        if (!MarshalRemoteValue(src, val_idx, dst, depth + 1u, ancestors, err)) {
            if (src != dst) lua_pop(src, 2);
            lua_settop(dst, dst_entry);
            return false;
        }
        lua_rawset(dst, dst_idx);
        lua_pop(src, 1);
    }
    return true;
}

constexpr int kRemoteFirstArgIdx = 3;

struct RemoteCallCtx {
    Host* host = nullptr;
    lua_State* caller_l = nullptr;
    lua_State* target_l = nullptr;
    Str target_mod;
    int fn_ref = LUA_NOREF;
    int argc = 0;
    int ret_src_base = 0;
    int raw_nret = 0;
    bool failed = false;
    Str err;
    ankerl::unordered_dense::set<const void*> ancestors;
    std::vector<int> ret_refs;
};

int SameVmRemoteTrampoline(lua_State* l) {
    auto* ctx = static_cast<RemoteCallCtx*>(lua_touserdata(l, lua_upvalueindex(1)));
    const int argc = lua_gettop(l);
    if (!lua_checkstack(l, argc + kLuaStackHeadroom)) {
        ctx->err = "remote.call stack limit exceeded";
        ctx->failed = true;
        return 0;
    }
    const int call_base = lua_gettop(l);
    lua_getref(l, ctx->fn_ref);
    for (int i = 1; i <= argc; ++i) {
        ctx->ancestors.clear();
        if (!MarshalRemoteValue(l, i, l, 0u, ctx->ancestors, ctx->err)) {
            ctx->failed = true;
            return 0;
        }
    }
    ++ctx->host->remote_call_depth;
    const int invoke_rc = ctx->host->Invoke(ctx->target_mod, argc, LUA_MULTRET, true, nullptr, true);
    --ctx->host->remote_call_depth;
    if (invoke_rc != 0) {
        if (invoke_rc == LUA_ERRMEM) {
            ctx->err = "remote.call target out of memory";
        } else if (lua_type(l, -1) == LUA_TSTRING) {
            const char* msg = lua_tostring(l, -1);
            ctx->err = msg != nullptr ? Str(msg) : Str("remote.call target failed");
        } else {
            ctx->err = "remote.call target failed";
        }
        ctx->failed = true;
        return 0;
    }
    const int raw_nret = lua_gettop(l) - call_base;
    if (!lua_checkstack(l, raw_nret + kLuaStackHeadroom)) {
        ctx->err = "remote.call stack limit exceeded";
        ctx->failed = true;
        return 0;
    }
    for (int i = 0; i < raw_nret; ++i) {
        ctx->ancestors.clear();
        if (!MarshalRemoteValue(l, call_base + 1 + i, l, 0u, ctx->ancestors, ctx->err)) {
            ctx->failed = true;
            return 0;
        }
    }
    return raw_nret;
}

int CrossVmMarshalReturnsTrampoline(lua_State* caller_l) {
    auto* ctx = static_cast<RemoteCallCtx*>(lua_touserdata(caller_l, 1));
    if (!lua_checkstack(caller_l, kLuaStackHeadroom + 2)) {
        ctx->err = "remote.call caller stack limit exceeded";
        ctx->failed = true;
        return 0;
    }
    ctx->ret_refs.reserve(static_cast<usize>(ctx->raw_nret));
    for (int i = 0; i < ctx->raw_nret; ++i) {
        ctx->ancestors.clear();
        if (!MarshalRemoteValue(ctx->target_l, ctx->ret_src_base + i, caller_l, 0u, ctx->ancestors, ctx->err)) {
            ctx->failed = true;
            return 0;
        }
        const int ref = lua_ref(caller_l, -1);
        lua_pop(caller_l, 1);
        ctx->ret_refs.push_back(ref);
    }
    return 0;
}

int CrossVmTargetTrampoline(lua_State* target_l) {
    auto* ctx = static_cast<RemoteCallCtx*>(lua_touserdata(target_l, 1));
    if (!lua_checkstack(target_l, ctx->argc + kLuaStackHeadroom)) {
        ctx->err = "remote.call target stack limit exceeded";
        ctx->failed = true;
        return 0;
    }
    const int call_base = lua_gettop(target_l);
    lua_getref(target_l, ctx->fn_ref);
    for (int i = 0; i < ctx->argc; ++i) {
        ctx->ancestors.clear();
        if (!MarshalRemoteValue(ctx->caller_l, kRemoteFirstArgIdx + i, target_l, 0u, ctx->ancestors, ctx->err)) {
            ctx->failed = true;
            return 0;
        }
    }
    ++ctx->host->remote_call_depth;
    const int invoke_rc = ctx->host->Invoke(ctx->target_mod, ctx->argc, LUA_MULTRET, true, nullptr, true);
    --ctx->host->remote_call_depth;
    if (invoke_rc != 0) {
        if (invoke_rc == LUA_ERRMEM) {
            ctx->err = "remote.call target out of memory";
        } else if (lua_type(target_l, -1) == LUA_TSTRING) {
            const char* msg = lua_tostring(target_l, -1);
            ctx->err = msg != nullptr ? Str(msg) : Str("remote.call target failed");
        } else {
            ctx->err = "remote.call target failed";
        }
        ctx->failed = true;
        return 0;
    }
    ctx->ret_src_base = call_base + 1;
    ctx->raw_nret = lua_gettop(target_l) - call_base;
    if (ctx->raw_nret > 0) {
        const int ret_rc = lua_cpcall(ctx->caller_l, &CrossVmMarshalReturnsTrampoline, ctx);
        if (ret_rc != 0) {
            ctx->failed = true;
            if (ctx->err.empty()) {
                ctx->err = ret_rc == LUA_ERRMEM ? Str("remote.call out of memory marshaling return values")
                                                : Str("remote.call failed marshaling return values");
            }
        }
    }
    return 0;
}

int RemoteAddInterface(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "remote.add_interface");
    const StrView name = CheckedName(state, 1);
    luaL_checktype(state, 2, LUA_TTABLE);
    if (const auto it = host.remote_interfaces.find(Str(name));
        it != host.remote_interfaces.end() && it->second.owner_mod != host.current_mod_id) {
        luaL_error(state, "remote interface already owned by another mod");
    }
    ankerl::unordered_dense::map<Str, int> methods;
    Str err;
    lua_pushnil(state);
    while (lua_next(state, 2) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING || lua_type(state, -1) != LUA_TFUNCTION) {
            lua_pop(state, 2);
            err = "remote.add_interface requires string keys mapped to functions";
            break;
        }
        usize klen = 0;
        const StrView mname{lua_tolstring(state, -2, &klen), klen};
        if (mname.empty() || mname.contains('\0')) {
            lua_pop(state, 2);
            err = "remote interface method name must be non-empty";
            break;
        }
        methods.emplace(Str(mname), lua_ref(state, -1));
        lua_pop(state, 1);
    }
    if (!err.empty()) {
        for (const auto& [_, ref] : methods) lua_unref(state, ref);
        internal::RaiseLuauError(state, err);
    }
    const Str key(name);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    if (const auto own = std::ranges::find(rt.registered_remotes, key, &Host::SavedRemoteInterface::name);
        own != rt.registered_remotes.end()) {
        for (const auto& [_, ref] : own->methods) lua_unref(state, ref);
        own->methods = methods;
    } else {
        rt.registered_remotes.push_back(Host::SavedRemoteInterface{key, methods});
    }
    host.remote_interfaces.insert_or_assign(key, Host::RemoteInterface{Str(host.current_mod_id), std::move(methods)});
    return 0;
}

int RemoteRemoveInterface(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "remote.remove_interface");
    const Str key(CheckedName(state, 1));
    const auto it = host.remote_interfaces.find(key);
    if (it == host.remote_interfaces.end() || it->second.owner_mod != host.current_mod_id) {
        lua_pushboolean(state, 0);
        return 1;
    }
    host.remote_interfaces.erase(it);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    if (const auto own = std::ranges::find(rt.registered_remotes, key, &Host::SavedRemoteInterface::name);
        own != rt.registered_remotes.end()) {
        for (const auto& [_, ref] : own->methods) lua_unref(state, ref);
        rt.registered_remotes.erase(own);
    }
    lua_pushboolean(state, 1);
    return 1;
}

int RemoteInterfaces(lua_State* state) {
    auto& host = *GetHost(state);
    lua_createtable(state, 0, static_cast<int>(host.remote_interfaces.size()));
    for (const auto& [name, iface] : host.remote_interfaces) {
        PushStrView(state, name);
        lua_createtable(state, 0, static_cast<int>(iface.methods.size()));
        for (const auto& [mname, _] : iface.methods) {
            PushStrView(state, mname);
            lua_pushboolean(state, 1);
            lua_rawset(state, kLuaTableRawSetIdx);
        }
        lua_rawset(state, kLuaTableRawSetIdx);
    }
    return 1;
}

int RemoteCall(lua_State* state) {
    auto& host = *GetHost(state);
    const StrView iface_name = CheckedName(state, 1);
    const StrView method_name = CheckedName(state, 2);
    if (host.remote_call_depth >= kMaxRemoteCallDepth)
        luaL_error(state, "remote.call recursion depth exceeded (max 64)");
    const auto iit = host.remote_interfaces.find(Str(iface_name));
    if (iit == host.remote_interfaces.end()) luaL_error(state, "Unknown remote interface");
    const auto mit = iit->second.methods.find(Str(method_name));
    if (mit == iit->second.methods.end()) luaL_error(state, "Unknown method on remote interface");

    const StrView owner_mod_view = iit->second.owner_mod;
    const int fn_ref = mit->second;
    lua_State* target_l = host.FindModState(owner_mod_view);
    if (target_l == nullptr) luaL_error(state, "Remote interface owner VM is unavailable");

    const int argc = lua_gettop(state) - 2;
    const int caller_base = lua_gettop(state);
    const int target_base = lua_gettop(target_l);
    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    int nret = 0;
    {
        RemoteCallCtx ctx{};
        ctx.host = &host;
        ctx.caller_l = state;
        ctx.target_l = target_l;
        ctx.fn_ref = fn_ref;
        ctx.argc = argc;

        if (target_l == state) {
            // Same-VM call: wrap marshaling + target execution in lua_pcall on state before allocating in ctx.
            if (!lua_checkstack(state, kLuaStackHeadroom)) {
                ctx.failed = true;
                ctx.err = "remote.call stack limit exceeded";
            } else {
                lua_pushlightuserdata(state, &ctx);
                lua_pushcclosure(state, &SameVmRemoteTrampoline, "remote.call", 1);
                lua_insert(state, kRemoteFirstArgIdx);
                ctx.target_mod = Str(owner_mod_view);
                const int rc = lua_pcall(state, argc, LUA_MULTRET, 0);
                if (rc != 0) {
                    ctx.failed = true;
                    if (ctx.err.empty()) {
                        if (rc == LUA_ERRMEM) {
                            ctx.err = "remote.call out of memory";
                        } else if (lua_type(state, -1) == LUA_TSTRING) {
                            const char* msg = lua_tostring(state, -1);
                            ctx.err = msg != nullptr ? Str(msg) : Str("remote.call failed");
                        } else {
                            ctx.err = "remote.call failed";
                        }
                    }
                } else if (!ctx.failed) {
                    nret = lua_gettop(state) - 2;
                }
            }
        } else {
            // Cross-VM call: isolate target_l allocations inside lua_cpcall(target_l, ...) and guard target_l stack
            // with RAII so OOM in either VM never crosses thread boundaries or leaks target_l stack slots.
            ctx.target_mod = Str(owner_mod_view);
            auto target_stack_guard = core::raii::MakeScopeExit([&] { lua_settop(target_l, target_base); });
            auto ret_refs_guard = core::raii::MakeScopeExit([&] {
                for (const int ref : ctx.ret_refs) lua_unref(state, ref);
            });
            const int target_rc = lua_cpcall(target_l, &CrossVmTargetTrampoline, &ctx);
            lua_settop(state, caller_base);
            if (target_rc != 0) {
                ctx.failed = true;
                if (ctx.err.empty()) {
                    if (target_rc == LUA_ERRMEM) {
                        ctx.err = "remote.call target out of memory";
                    } else if (lua_type(target_l, -1) == LUA_TSTRING) {
                        const char* msg = lua_tostring(target_l, -1);
                        ctx.err = msg != nullptr ? Str(msg) : Str("remote.call target failed");
                    } else {
                        ctx.err = "remote.call target failed";
                    }
                }
            }
            if (!ctx.failed) {
                const int ret_count = static_cast<int>(ctx.ret_refs.size());
                if (!lua_checkstack(state, ret_count + kLuaStackHeadroom)) {
                    ctx.failed = true;
                    ctx.err = "remote.call caller stack limit exceeded";
                } else {
                    for (const int ref : ctx.ret_refs) {
                        if (ref == LUA_REFNIL) {
                            lua_pushnil(state);
                        } else {
                            lua_getref(state, ref);
                        }
                    }
                    nret = ret_count;
                }
            }
        }

        failed = ctx.failed;
        if (failed) {
            if (target_l != state) lua_settop(target_l, target_base);
            lua_settop(state, caller_base);
            const usize n = std::min(ctx.err.size(), sizeof(err_buf) - 1u);
            std::copy_n(ctx.err.data(), n, err_buf);
            err_buf[n] = '\0';
        }
    }
    if (failed) internal::RaiseLuauError(state, err_buf);
    return nret;
}

int CommandsAdd(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "commands.add_command");
    const StrView name = CheckedName(state, 1);
    if (name.contains(' ')) luaL_error(state, "Command name cannot contain spaces");
    usize hlen = 0;
    const char* hraw = luaL_checklstring(state, 2, &hlen);
    constexpr int kCommandFnArgIdx = 3;
    luaL_checktype(state, kCommandFnArgIdx, LUA_TFUNCTION);
    const Str key(name);
    if (const auto it = host.commands.find(key);
        it != host.commands.end() && it->second.owner_mod != host.current_mod_id) {
        luaL_error(state, "Command already registered by another mod");
    }
    const int ref = lua_ref(state, kCommandFnArgIdx);
    const Str help_text{hraw, hlen};
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    if (const auto own = std::ranges::find(rt.registered_commands, key, &Host::SavedCommand::name);
        own != rt.registered_commands.end()) {
        lua_unref(state, own->fn_ref);
        own->help = help_text;
        own->fn_ref = ref;
    } else {
        rt.registered_commands.push_back(Host::SavedCommand{key, help_text, ref});
    }
    host.commands.insert_or_assign(key, Host::RegisteredCommand{Str(host.current_mod_id), help_text, ref});
    return 0;
}

int CommandsRemove(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "commands.remove_command");
    const Str key(CheckedName(state, 1));
    const auto it = host.commands.find(key);
    if (it == host.commands.end() || it->second.owner_mod != host.current_mod_id) {
        lua_pushboolean(state, 0);
        return 1;
    }
    host.commands.erase(it);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    if (const auto own = std::ranges::find(rt.registered_commands, key, &Host::SavedCommand::name);
        own != rt.registered_commands.end()) {
        lua_unref(state, own->fn_ref);
        rt.registered_commands.erase(own);
    }
    lua_pushboolean(state, 1);
    return 1;
}

} // namespace

namespace internal {

void RegisterLuauCommands(lua_State* state, LuauHost::Impl* host) {
    PushLibTable(state, host, "remote",
                 {{"add_interface", &RemoteAddInterface},
                  {"remove_interface", &RemoteRemoveInterface},
                  {"call", &RemoteCall},
                  {"interfaces", &RemoteInterfaces}});
    PushLibTable(state, host, "commands", {{"add_command", &CommandsAdd}, {"remove_command", &CommandsRemove}});
}

} // namespace internal

Expected<Str, LuauError> LuauHost::ExecuteCommand(StrView name, StrView arg) {
    const auto it = m_impl->commands.find(Str(name));
    if (it == m_impl->commands.end()) return std::unexpected(LuauError{"Unknown command: " + Str(name)});
    const Str owner = it->second.owner_mod;
    const int fn_ref = it->second.fn_ref;
    lua_State* state = m_impl->FindModState(owner);
    if (state == nullptr) return std::unexpected(LuauError{"Luau mod VM not initialized"});
    lua_getref(state, fn_ref);
    lua_createtable(state, 0, 2);
    PushStrView(state, name);
    lua_setfield(state, -2, "name");
    PushStrView(state, arg);
    lua_setfield(state, -2, "parameter");
    const int rc = m_impl->CallLuaRef(owner, fn_ref, 1, 1);
    Str out;
    if (lua_type(state, -1) == LUA_TSTRING) {
        usize len = 0;
        const char* raw = lua_tolstring(state, -1, &len);
        out.assign(raw, len);
    }
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{out.empty() ? "Command callback failed" : out});
    return out;
}

std::vector<ModCommandInfo> LuauHost::Commands() const {
    std::vector<ModCommandInfo> list;
    list.reserve(m_impl->commands.size());
    for (const auto& [name, cmd] : m_impl->commands) {
        list.push_back(ModCommandInfo{name, cmd.help, cmd.owner_mod});
    }
    std::ranges::sort(list, {}, &ModCommandInfo::name);
    return list;
}

} // namespace sim
