#include <engine/core/raii/scope_exit.hpp>

#include "luau_values.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>

namespace sim {
namespace {

using Host = LuauHost::Impl;

constexpr u32 kMaxRemoteCallDepth = 64u;
constexpr u32 kMaxMarshalDepth = 256u;
constexpr int kLuaTableRawSetIdx = -3;
constexpr int kLuaStackHeadroom = 6;

bool MarshalRemoteValue(lua_State* l, int idx, u32 depth, ankerl::unordered_dense::set<const void*>& ancestors,
                        Str& err) {
    if (depth > kMaxMarshalDepth) {
        err = "remote.call marshaling exceeded safety table depth (256)";
        return false;
    }
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int vt = lua_type(l, abs_idx);
    lua_checkstack(l, kLuaStackHeadroom);
    if (vt == LUA_TNIL || vt == LUA_TBOOLEAN || vt == LUA_TSTRING) {
        lua_pushvalue(l, abs_idx);
        return true;
    }
    if (vt == LUA_TNUMBER) {
        const f64 n = lua_tonumber(l, abs_idx);
        if (!std::isfinite(n)) {
            err = "remote.call numbers must be finite";
            return false;
        }
        lua_pushnumber(l, n);
        return true;
    }
    if (vt != LUA_TTABLE) {
        err = Str("remote.call only marshals primitives and plain tables, got ") + lua_typename(l, vt);
        return false;
    }
    const void* ptr = lua_topointer(l, abs_idx);
    if (!ancestors.insert(ptr).second) {
        err = "remote.call cannot marshal cyclic tables";
        return false;
    }
    auto guard = core::raii::MakeScopeExit([&] { ancestors.erase(ptr); });
    lua_newtable(l);
    const int dst_idx = lua_gettop(l);
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        const int kt = lua_type(l, -2);
        if (kt != LUA_TSTRING && kt != LUA_TNUMBER) {
            lua_pop(l, 3);
            err = "remote.call table keys must be strings or finite numbers";
            return false;
        }
        if (kt == LUA_TNUMBER && !std::isfinite(lua_tonumber(l, -2))) {
            lua_pop(l, 3);
            err = "remote.call numeric keys must be finite";
            return false;
        }
        lua_pushvalue(l, -2);
        if (!MarshalRemoteValue(l, -2, depth + 1u, ancestors, err)) {
            lua_pop(l, 4);
            return false;
        }
        lua_rawset(l, dst_idx);
        lua_pop(l, 1);
    }
    return true;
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

    const Str target_mod = iit->second.owner_mod;
    const int fn_ref = mit->second;
    const int argc = lua_gettop(state) - 2;
    const int base_top = lua_gettop(state);
    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    int nret = 0;
    {
        Str err;
        ankerl::unordered_dense::set<const void*> ancestors;
        lua_checkstack(state, argc + kLuaStackHeadroom);
        lua_getref(state, fn_ref);
        constexpr int kRemoteFirstArgIdx = 3;
        for (int i = 0; i < argc; ++i) {
            ancestors.clear();
            if (!MarshalRemoteValue(state, kRemoteFirstArgIdx + i, 0u, ancestors, err)) {
                failed = true;
                break;
            }
        }
        if (!failed) {
            ++host.remote_call_depth;
            auto depth_guard = core::raii::MakeScopeExit([&] { --host.remote_call_depth; });
            if (host.Invoke(target_mod, argc, LUA_MULTRET, true, nullptr, true) != 0) {
                const char* msg = lua_tostring(state, -1);
                err = msg != nullptr ? Str(msg) : Str("remote.call target failed");
                failed = true;
            } else {
                const int raw_nret = lua_gettop(state) - base_top;
                const int ret_dst_start = lua_gettop(state);
                for (int i = 0; i < raw_nret; ++i) {
                    ancestors.clear();
                    if (!MarshalRemoteValue(state, base_top + 1 + i, 0u, ancestors, err)) {
                        failed = true;
                        break;
                    }
                }
                if (!failed) {
                    for (int i = 0; i < raw_nret; ++i) lua_remove(state, base_top + 1);
                    nret = lua_gettop(state) - (ret_dst_start - raw_nret);
                }
            }
        }
        if (failed) {
            lua_settop(state, base_top);
            const usize n = std::min(err.size(), sizeof(err_buf) - 1u);
            std::copy_n(err.data(), n, err_buf);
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
    if (!m_impl->l) return std::unexpected(LuauError{"Luau host not initialized"});
    const auto it = m_impl->commands.find(Str(name));
    if (it == m_impl->commands.end()) return std::unexpected(LuauError{"Unknown command: " + Str(name)});
    const Str owner = it->second.owner_mod;
    const int fn_ref = it->second.fn_ref;
    lua_State* state = m_impl->l;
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
