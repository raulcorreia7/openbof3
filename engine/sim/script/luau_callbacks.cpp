#include <engine/core/log/log.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include "luau_callbacks_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sim {
namespace {

using Host = LuauHost::Impl;

constexpr u32 kMaxRemoteCallDepth = 8u;
constexpr u32 kMaxMarshalDepth = 16u;
constexpr usize kErrorBufBytes = 256u;
constexpr int kLuaTableRawSetIdx = -3;
constexpr int kLuaStackHeadroom = 6;

void RaiseStackError(lua_State* state, StrView msg) {
    char buf[kErrorBufBytes];
    const usize n = std::min(msg.size(), sizeof(buf) - 1u);
    std::copy_n(msg.data(), n, buf);
    buf[n] = '\0';
    luaL_error(state, "%s", buf);
}

int EventsSubscribe(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "events.subscribe");
    const StrID id{CheckedName(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 order = host.SystemOrderFor(rt);
    if (!host.pending) {
        host.ConnectEvents();
        host.AddEventHandler(id, {Str(host.current_mod_id), ref, order, rt.registered_events.size()});
    }
    rt.registered_events.emplace_back(id, ref);
    return 0;
}

bool ReadEventTable(lua_State* state, int index, std::vector<std::pair<Str, LuauScalar>>& out) {
    out.clear();
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            lua_pop(state, 2);
            return false;
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(state, -2, &klen);
        const StrView key{kraw, klen};
        if (key.empty() || key.contains('\0')) {
            lua_pop(state, 2);
            return false;
        }
        const int vt = lua_type(state, -1);
        if (vt == LUA_TBOOLEAN) {
            out.emplace_back(Str(key), LuauScalar{lua_toboolean(state, -1) != 0});
        } else if (vt == LUA_TNUMBER) {
            const f64 num = lua_tonumber(state, -1);
            if (!std::isfinite(num)) {
                lua_pop(state, 2);
                return false;
            }
            out.emplace_back(Str(key), LuauScalar{num});
        } else if (vt == LUA_TSTRING) {
            usize vlen = 0;
            const char* vraw = lua_tolstring(state, -1, &vlen);
            out.emplace_back(Str(key), LuauScalar{Str{vraw, vlen}});
        } else {
            lua_pop(state, 2);
            return false;
        }
        lua_pop(state, 1);
    }
    return true;
}

void NotifyScriptEventHook(Host& host, StrID id, Span<const std::pair<Str, LuauScalar>> fields, bool immediate) {
    if (!host.script_event_hook) return;
    host.script_event_hook(id, fields, immediate);
}

template <bool Immediate> int DispatchLuaEvent(lua_State* state) {
    auto& host = *GetHost(state);
    if (host.in_on_load) luaL_error(state, "Cannot emit or trigger events during script.on_load");
    const StrID id{CheckedName(state, 1)};
    const int payload_type = lua_type(state, 2);
    if (payload_type == LUA_TTABLE) {
        if (!ReadEventTable(state, 2, host.pending_event_fields)) {
            host.pending_event_fields.clear();
            luaL_error(state,
                       Immediate
                           ? "events.trigger table payload must map non-empty strings to finite numbers, strings, or "
                             "booleans"
                           : "events.emit table payload must map non-empty strings to finite numbers, strings, or "
                             "booleans");
        }
        std::vector<std::pair<Str, LuauScalar>> fields = std::move(host.pending_event_fields);
        host.pending_event_fields.clear();
        if (host.pending) {
            host.pending->structured_events.push_back({id, std::move(fields), true});
        } else if constexpr (Immediate) {
            const u64 gen = host.event_handlers_generation;
            if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
                const auto& handlers = it->second;
                for (usize i = 0u; i < handlers.size(); ++i) {
                    const auto& handler = handlers[i];
                    internal::CallOneStructured(host, handler.mod_id, handler.fn_ref, fields);
                    if (host.event_handlers_generation != gen) break;
                }
            }
            NotifyScriptEventHook(host, id, fields, true);
        } else {
            host.ConnectStructuredEvents();
            host.world.EventsBus().Emit<LuauStructuredEvent>(LuauStructuredEvent{id, std::move(fields), true});
        }
        return 0;
    }
    f64 payload = 0.0;
    const bool has_number = (payload_type != LUA_TNONE && payload_type != LUA_TNIL);
    if (has_number && !ReadNumber(state, 2, payload)) {
        luaL_error(state, Immediate ? "events.trigger payload must be nil, a finite number, or a table"
                                    : "events.emit payload must be nil, a finite number, or a table");
    }
    auto make_hook_fields = [&] {
        std::vector<std::pair<Str, LuauScalar>> fields;
        if (has_number) fields.emplace_back("value", LuauScalar{payload});
        return fields;
    };
    if (host.pending) {
        host.pending->events.push_back({id, payload});
        if (host.script_event_hook) host.pending->hook_events.push_back({id, make_hook_fields(), true});
    } else if constexpr (Immediate) {
        const u64 gen = host.event_handlers_generation;
        if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
            const auto& handlers = it->second;
            for (usize i = 0u; i < handlers.size(); ++i) {
                const auto& handler = handlers[i];
                internal::CallOne(host, handler.mod_id, handler.fn_ref, payload);
                if (host.event_handlers_generation != gen) break;
            }
        }
        if (host.script_event_hook) {
            NotifyScriptEventHook(host, id, make_hook_fields(), true);
        }
    } else {
        host.world.EventsBus().Emit<LuauNamedEvent>(id, payload);
        if (host.script_event_hook) {
            host.ConnectScriptHook();
            host.world.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{id, make_hook_fields()});
        }
    }
    return 0;
}

int EventsEmit(lua_State* state) {
    return DispatchLuaEvent<false>(state);
}

int EventsTrigger(lua_State* state) {
    return DispatchLuaEvent<true>(state);
}

// --- script.* lifecycle hooks ---

template <int Host::ModRuntime::* Slot> int ScriptRegisterLifecycle(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "script.lifecycle");
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    host.SystemOrderFor(rt);
    int& slot = rt.*Slot;
    if (lua_isnoneornil(state, 1)) {
        if (slot != LUA_NOREF) {
            lua_unref(state, slot);
            slot = LUA_NOREF;
        }
        return 0;
    }
    luaL_checktype(state, 1, LUA_TFUNCTION);
    const int ref = lua_ref(state, 1);
    if (slot != LUA_NOREF) lua_unref(state, slot);
    slot = ref;
    return 0;
}

int ScriptOnNthTick(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "script.on_nth_tick");
    u64 interval = 0u;
    if (!ReadNumber(state, 1, interval) || interval == 0u) {
        luaL_error(state, "script.on_nth_tick interval must be a positive integer");
    }
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 order = host.SystemOrderFor(rt);
    const auto existing = std::ranges::find_if(rt.nth_tick_refs, [&](const auto& p) { return p.first == interval; });
    if (lua_isnoneornil(state, 2)) {
        if (existing != rt.nth_tick_refs.end()) {
            lua_unref(state, existing->second);
            rt.nth_tick_refs.erase(existing);
        }
        if (!host.pending) {
            if (std::erase_if(host.nth_tick_handlers, [&](const Host::NthTickHandlerRef& h) {
                    return h.mod_id == host.current_mod_id && h.interval == interval;
                }) > 0u) {
                ++host.nth_tick_generation;
            }
            host.SyncNthTickSystem();
        }
        return 0;
    }
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    if (existing != rt.nth_tick_refs.end()) {
        lua_unref(state, existing->second);
        existing->second = ref;
    } else {
        rt.nth_tick_refs.emplace_back(interval, ref);
    }
    if (!host.pending) {
        std::erase_if(host.nth_tick_handlers, [&](const Host::NthTickHandlerRef& h) {
            return h.mod_id == host.current_mod_id && h.interval == interval;
        });
        host.nth_tick_handlers.push_back(
            Host::NthTickHandlerRef{Str(host.current_mod_id), interval, ref, order, rt.nth_tick_refs.size()});
        std::ranges::sort(
            host.nth_tick_handlers, [](const Host::NthTickHandlerRef& a, const Host::NthTickHandlerRef& b) {
                return std::tie(a.mod_order, a.interval, a.seq) < std::tie(b.mod_order, b.interval, b.seq);
            });
        ++host.nth_tick_generation;
        host.SyncNthTickSystem();
    }
    return 0;
}

// --- remote.* cross-mod RPC ---

bool MarshalRemoteValue(lua_State* l, int idx, u32 depth, std::vector<const void*>& ancestors, Str& err) {
    if (depth > kMaxMarshalDepth) {
        err = "remote.call marshaling exceeded maximum table depth (16)";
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
    if (std::ranges::contains(ancestors, ptr)) {
        err = "remote.call cannot marshal cyclic tables";
        return false;
    }
    ancestors.push_back(ptr);
    lua_newtable(l);
    const int dst_idx = lua_gettop(l);
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        const int kt = lua_type(l, -2);
        if (kt != LUA_TSTRING && kt != LUA_TNUMBER) {
            lua_pop(l, 3);
            ancestors.pop_back();
            err = "remote.call table keys must be strings or finite numbers";
            return false;
        }
        if (kt == LUA_TNUMBER && !std::isfinite(lua_tonumber(l, -2))) {
            lua_pop(l, 3);
            ancestors.pop_back();
            err = "remote.call numeric keys must be finite";
            return false;
        }
        lua_pushvalue(l, -2);
        if (!MarshalRemoteValue(l, -2, depth + 1u, ancestors, err)) {
            lua_pop(l, 4);
            ancestors.pop_back();
            return false;
        }
        lua_rawset(l, dst_idx);
        lua_pop(l, 1);
    }
    ancestors.pop_back();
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
        const char* kraw = lua_tolstring(state, -2, &klen);
        const StrView mname{kraw, klen};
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
        RaiseStackError(state, err);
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
        lua_pushlstring(state, name.data(), name.size());
        lua_createtable(state, 0, static_cast<int>(iface.methods.size()));
        for (const auto& [mname, _] : iface.methods) {
            lua_pushlstring(state, mname.data(), mname.size());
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
    if (host.remote_call_depth >= kMaxRemoteCallDepth) {
        luaL_error(state, "remote.call recursion depth exceeded (max 8)");
    }
    const auto iit = host.remote_interfaces.find(Str(iface_name));
    if (iit == host.remote_interfaces.end()) luaL_error(state, "Unknown remote interface");
    const auto mit = iit->second.methods.find(Str(method_name));
    if (mit == iit->second.methods.end()) luaL_error(state, "Unknown method on remote interface");

    const Str target_mod = iit->second.owner_mod;
    const int fn_ref = mit->second;
    const int argc = lua_gettop(state) - 2;
    const int base_top = lua_gettop(state);
    char err_buf[kErrorBufBytes];
    bool failed = false;
    int nret = 0;
    {
        Str err;
        std::vector<const void*> ancestors;
        lua_checkstack(state, argc + kLuaStackHeadroom);
        lua_getref(state, fn_ref);
        for (int i = 0; i < argc; ++i) {
            ancestors.clear();
            if (!MarshalRemoteValue(state, 3 + i, 0u, ancestors, err)) {
                failed = true;
                break;
            }
        }
        if (!failed) {
            ++host.remote_call_depth;
            auto depth_guard = core::raii::MakeScopeExit([&] { --host.remote_call_depth; });
            const int rc = host.Invoke(target_mod, argc, LUA_MULTRET, true, nullptr, true);
            if (rc != 0) {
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
                    // Remove raw unmarshaled return values, keeping only marshaled clones on top.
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
    if (failed) RaiseStackError(state, err_buf);
    return nret;
}

// --- commands.* ---

int CommandsAdd(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "commands.add_command");
    const StrView name = CheckedName(state, 1);
    if (name.contains(' ')) luaL_error(state, "Command name cannot contain spaces");
    usize hlen = 0;
    const char* hraw = luaL_checklstring(state, 2, &hlen);
    luaL_checktype(state, 3, LUA_TFUNCTION);
    const Str key(name);
    if (const auto it = host.commands.find(key);
        it != host.commands.end() && it->second.owner_mod != host.current_mod_id) {
        luaL_error(state, "Command already registered by another mod");
    }
    const int ref = lua_ref(state, 3);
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

std::vector<std::pair<Str, u64>> OrderedModsByOrder(const Host& host) {
    std::vector<std::pair<Str, u64>> list;
    list.reserve(host.mods.size());
    for (const auto& [mod_id, rt] : host.mods) list.emplace_back(mod_id, rt.system_order);
    std::ranges::sort(
        list, [](const auto& a, const auto& b) { return std::tie(a.second, a.first) < std::tie(b.second, b.first); });
    return list;
}

} // namespace

} // namespace sim

namespace sim::internal {

Host& RegistrationHost(lua_State* state, cstr api) {
    auto& host = *GetHost(state);
    if (host.in_on_load) luaL_error(state, "%s is not allowed during script.on_load", api);
    if (host.current_mod_id.empty()) luaL_error(state, "%s requires an active mod", api);
    if (host.CallbacksLive()) luaL_error(state, "%s is not allowed during callback dispatch", api);
    return host;
}

i32 CheckedPriority(lua_State* state, int index) {
    i32 priority{};
    if (!ReadNumber(state, index, priority)) luaL_error(state, "Priority must be a finite 32-bit integer");
    return priority;
}

void PushLuauScalar(lua_State* state, const LuauScalar& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        lua_pushnil(state);
    } else if (const auto* b = std::get_if<bool>(&value)) {
        lua_pushboolean(state, *b ? 1 : 0);
    } else if (const auto* n = std::get_if<f64>(&value)) {
        lua_pushnumber(state, *n);
    } else if (const auto* s = std::get_if<Str>(&value)) {
        lua_pushlstring(state, s->data(), s->size());
    }
}

void PushEventTable(lua_State* state, Span<const std::pair<Str, LuauScalar>> fields) {
    constexpr int kTableIndex = -3;
    lua_createtable(state, 0, static_cast<int>(fields.size()));
    for (const auto& [k, v] : fields) {
        lua_pushlstring(state, k.data(), k.size());
        PushLuauScalar(state, v);
        lua_rawset(state, kTableIndex);
    }
}

void CallOne(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_getref(host.l, fn_ref);
    lua_pushnumber(host.l, value);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(host.l, 1);
}

void CallOneStructured(Host& host, StrView mod, int fn_ref, Span<const std::pair<Str, LuauScalar>> fields) {
    lua_getref(host.l, fn_ref);
    PushEventTable(host.l, fields);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(host.l, 1);
}

int RegistrationResult(lua_State* state, bool ok, int ref) {
    if (!ok) lua_unref(state, ref);
    lua_pushboolean(state, ok);
    return 1;
}

} // namespace sim::internal

namespace sim {

void LuauHost::Impl::ConnectEvents() {
    if (event_bridge.Active()) return;
    event_bridge = world.EventsBus().Subscribe<LuauNamedEvent>([this](const LuauNamedEvent& event) {
        const u64 gen = event_handlers_generation;
        const auto it = event_handlers.find(event.name);
        if (it == event_handlers.end()) return;
        const auto& handlers = it->second;
        for (usize i = 0u; i < handlers.size(); ++i) {
            const auto& handler = handlers[i];
            internal::CallOne(*this, handler.mod_id, handler.fn_ref, event.payload);
            if (event_handlers_generation != gen) break;
        }
    });
}

void LuauHost::Impl::ConnectStructuredEvents() {
    if (structured_event_bridge.Active()) return;
    structured_event_bridge =
        world.EventsBus().Subscribe<LuauStructuredEvent>([this](const LuauStructuredEvent& event) {
            const u64 gen = event_handlers_generation;
            if (const auto it = event_handlers.find(event.name); it != event_handlers.end()) {
                const auto& handlers = it->second;
                for (usize i = 0u; i < handlers.size(); ++i) {
                    const auto& handler = handlers[i];
                    internal::CallOneStructured(*this, handler.mod_id, handler.fn_ref, event.fields);
                    if (event_handlers_generation != gen) break;
                }
            }
            if (event.from_script && script_event_hook) {
                script_event_hook(event.name, event.fields, false);
            }
        });
}

void LuauHost::Impl::ConnectScriptHook() {
    if (script_hook_bridge.Active()) return;
    script_hook_bridge = world.EventsBus().Subscribe<ScriptHookEvent>([this](const ScriptHookEvent& event) {
        if (script_event_hook) script_event_hook(event.name, event.fields, false);
    });
}

void LuauHost::SetScriptEventHook(ScriptEventHook hook) {
    m_impl->script_event_hook = std::move(hook);
    if (m_impl->script_event_hook) {
        m_impl->ConnectStructuredEvents();
        m_impl->ConnectScriptHook();
    } else {
        m_impl->script_hook_bridge.Reset();
    }
}

void LuauHost::DispatchEvent(StrID name, Span<const std::pair<StrView, LuauScalar>> fields) {
    if (!m_impl->l || name.empty()) return;
    const u64 gen = m_impl->event_handlers_generation;
    const auto it = m_impl->event_handlers.find(name);
    if (it == m_impl->event_handlers.end() || it->second.empty()) return;
    const auto& handlers = it->second;
    for (usize i = 0u; i < handlers.size(); ++i) {
        const auto& handler = handlers[i];
        lua_getref(m_impl->l, handler.fn_ref);
        lua_createtable(m_impl->l, 0, static_cast<int>(fields.size()));
        for (const auto& [k, v] : fields) {
            lua_pushlstring(m_impl->l, k.data(), k.size());
            internal::PushLuauScalar(m_impl->l, v);
            lua_rawset(m_impl->l, kLuaTableRawSetIdx);
        }
        if (m_impl->CallLuaRef(handler.mod_id, handler.fn_ref, 1, 0) != 0) lua_pop(m_impl->l, 1);
        if (m_impl->event_handlers_generation != gen) break;
    }
}

Expected<void, LuauError> LuauHost::DispatchOnInit() {
    if (!m_impl->l) return {};
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_init_ref == LUA_NOREF) continue;
        lua_getref(m_impl->l, it->second.on_init_ref);
        if (m_impl->CallLuaRef(mod_id, it->second.on_init_ref, 0, 0) != 0) {
            const char* err = lua_tostring(m_impl->l, -1);
            LuauError out{err != nullptr ? Str(err) : Str("script.on_init failed")};
            lua_pop(m_impl->l, 1);
            return std::unexpected(std::move(out));
        }
    }
    return {};
}

Expected<void, LuauError> LuauHost::DispatchOnLoad() {
    if (!m_impl->l) return {};
    lua_State* state = m_impl->l;
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_load_ref == LUA_NOREF) continue;
        auto& rt = it->second;
        const void* orig_storage = nullptr;
        if (rt.storage_ref != LUA_NOREF) {
            lua_getref(state, rt.storage_ref);
            orig_storage = lua_topointer(state, -1);
            lua_pop(state, 1);
            m_impl->SetStorageReadOnly(rt.storage_ref, true);
        }
        m_impl->in_on_load = true;
        auto guard = core::raii::MakeScopeExit([&] {
            m_impl->in_on_load = false;
            if (rt.storage_ref != LUA_NOREF) m_impl->SetStorageReadOnly(rt.storage_ref, false);
        });
        lua_getref(state, rt.on_load_ref);
        const int rc = m_impl->CallLuaRef(mod_id, rt.on_load_ref, 0, 0);
        if (rc != 0) {
            const char* err = lua_tostring(state, -1);
            LuauError out{err != nullptr ? Str(err) : Str("script.on_load failed")};
            lua_pop(state, 1);
            return std::unexpected(std::move(out));
        }
        if (orig_storage != nullptr && rt.env_ref != LUA_NOREF) {
            lua_getref(state, rt.env_ref);
            lua_rawgetfield(state, -1, "storage");
            const bool replaced = (lua_topointer(state, -1) != orig_storage);
            lua_pop(state, 1);
            if (replaced) {
                lua_getref(state, rt.storage_ref);
                lua_setfield(state, -2, "storage");
                lua_pop(state, 1);
                return std::unexpected(LuauError{"script.on_load cannot replace storage"});
            }
            lua_pop(state, 1);
        }
    }
    return {};
}

Expected<void, LuauError> LuauHost::DispatchOnConfigurationChanged(const ConfigurationChangeData& diff) {
    if (!m_impl->l) return {};
    lua_State* state = m_impl->l;
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_config_changed_ref == LUA_NOREF) continue;
        lua_getref(state, it->second.on_config_changed_ref);
        lua_createtable(state, 0, 2);
        lua_createtable(state, 0, static_cast<int>(diff.mod_changes.size()));
        for (const ModChangeEntry& entry : diff.mod_changes) {
            lua_pushlstring(state, entry.mod_id.data(), entry.mod_id.size());
            lua_createtable(state, 0, 2);
            if (entry.old_version) {
                lua_pushlstring(state, entry.old_version->data(), entry.old_version->size());
                lua_setfield(state, -2, "old_version");
            }
            if (entry.new_version) {
                lua_pushlstring(state, entry.new_version->data(), entry.new_version->size());
                lua_setfield(state, -2, "new_version");
            }
            lua_rawset(state, kLuaTableRawSetIdx);
        }
        lua_setfield(state, -2, "mod_changes");
        lua_pushboolean(state, diff.startup_settings_changed ? 1 : 0);
        lua_setfield(state, -2, "mod_startup_settings_changed");
        if (m_impl->CallLuaRef(mod_id, it->second.on_config_changed_ref, 1, 0) != 0) {
            const char* err = lua_tostring(state, -1);
            LuauError out{err != nullptr ? Str(err) : Str("script.on_configuration_changed failed")};
            lua_pop(state, 1);
            return std::unexpected(std::move(out));
        }
    }
    return {};
}

const ConfigurationChangeData& LuauHost::LastConfigurationChange() const noexcept {
    return m_impl->last_config_change;
}

u64 LuauHost::CurrentTick() const noexcept {
    return m_impl->current_tick;
}

void LuauHost::SetCurrentTick(u64 tick) noexcept {
    m_impl->current_tick = tick;
}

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

const ModGuiTree& LuauHost::GuiTree() const noexcept {
    return m_impl->gui_tree;
}

Expected<bool, LuauError> LuauHost::DispatchGuiEvent(const ModGuiEvent& event) {
    if (!m_impl->l) return false;
    const auto mit = m_impl->mods.find(event.owner_mod);
    if (mit == m_impl->mods.end() || mit->second.reload_generation != event.reload_generation) return false;
    const ModGuiNode* node = m_impl->gui_tree.Find(event.node_id);
    if (node == nullptr || node->owner_mod != event.owner_mod || node->reload_generation != event.reload_generation) {
        return false;
    }
    const int fn_ref =
        (event.kind == ModGuiEventKind::Click) ? mit->second.gui_click_ref : mit->second.gui_value_changed_ref;
    if (fn_ref == LUA_NOREF) return true;
    lua_State* state = m_impl->l;
    lua_getref(state, fn_ref);
    lua_createtable(state, 0, 5);
    lua_pushnumber(state, static_cast<f64>(event.node_id));
    lua_setfield(state, -2, "node_id");
    lua_pushlstring(state, event.owner_mod.data(), event.owner_mod.size());
    lua_setfield(state, -2, "owner_mod");
    lua_pushnumber(state, static_cast<f64>(event.reload_generation));
    lua_setfield(state, -2, "reload_generation");
    lua_pushnumber(state, event.numeric_value);
    lua_setfield(state, -2, "value");
    lua_pushlstring(state, event.text_value.data(), event.text_value.size());
    lua_setfield(state, -2, "text");
    if (m_impl->CallLuaRef(event.owner_mod, fn_ref, 1, 0) != 0) {
        const char* err = lua_tostring(state, -1);
        LuauError out{err != nullptr ? Str(err) : Str("GUI event callback failed")};
        lua_pop(state, 1);
        return std::unexpected(std::move(out));
    }
    return true;
}

void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host) {
    PushLibTable(state, host, "events",
                 {{"subscribe", &EventsSubscribe}, {"emit", &EventsEmit}, {"trigger", &EventsTrigger}});
    PushLibTable(state, host, "script",
                 {{"on_init", &ScriptRegisterLifecycle<&Host::ModRuntime::on_init_ref>},
                  {"on_load", &ScriptRegisterLifecycle<&Host::ModRuntime::on_load_ref>},
                  {"on_configuration_changed", &ScriptRegisterLifecycle<&Host::ModRuntime::on_config_changed_ref>},
                  {"on_nth_tick", &ScriptOnNthTick}});
    PushLibTable(state, host, "remote",
                 {{"add_interface", &RemoteAddInterface},
                  {"remove_interface", &RemoteRemoveInterface},
                  {"call", &RemoteCall},
                  {"interfaces", &RemoteInterfaces}});
    PushLibTable(state, host, "commands", {{"add_command", &CommandsAdd}, {"remove_command", &CommandsRemove}});
    internal::RegisterLuauRules(state, host);
    internal::RegisterLuauSystems(state, host);
}

void PushLibTable(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    lua_createtable(state, 0, static_cast<int>(functions.size()));
    for (const auto& [key, fn] : functions) {
        lua_pushlightuserdata(state, host);
        lua_pushcclosure(state, fn, key, 1);
        lua_setfield(state, -2, key);
    }
    lua_setglobal(state, name);
}

bool LuauHost::Impl::CallbacksLive() const noexcept {
    return callback_dispatch_depth != 0 || world.Dispatching();
}

int LuauHost::Impl::CallLuaRef(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context) {
    if (!l || fn_ref == LUA_NOREF) return LUA_ERRRUN;
    return Invoke(mod_id, nargs, nresults, true, context);
}

int LuauHost::Impl::Invoke(StrView mod_id, int nargs, int nresults, bool callback, const LuauRuleContext* context,
                           bool preserve_quota) {
    struct Frame {
        Impl& host;
        StrView mod{host.current_mod_id};
        const LuauRuleContext* rule{host.active_rule};
        u32 depth{host.callback_dispatch_depth};
        u64 ticks{host.interrupt_ticks};
        bool armed{host.interrupt_armed};
        bool keep_ticks;
        ~Frame() {
            host.current_mod_id = mod;
            host.active_rule = rule;
            host.callback_dispatch_depth = depth;
            if (!keep_ticks) host.interrupt_ticks = ticks;
            host.interrupt_armed = armed;
        }
    };
    const bool keep_ticks = preserve_quota && interrupt_armed;
    const Frame frame{*this,           current_mod_id,  active_rule, callback_dispatch_depth,
                      interrupt_ticks, interrupt_armed, keep_ticks};
    current_mod_id = mod_id;
    active_rule = context;
    if (callback) ++callback_dispatch_depth;
    if (!keep_ticks) interrupt_ticks = 0;
    interrupt_armed = true;
    return lua_pcall(l, nargs, nresults, 0);
}

Expected<Str, LuauError> LuauHost::ActivateOption(StrView mod_id, StrView id, i32 value) {
    const auto mod = m_impl->mods.find(mod_id);
    if (mod == m_impl->mods.end()) return std::unexpected(LuauError{"Unknown mod"});
    const auto& rt = mod->second;
    const auto option = std::ranges::find(rt.options, id, &LuauOption::id);
    if (option == rt.options.end() || option->Page()) return std::unexpected(LuauError{"Unknown control"});
    if (option->Editable() && (value < option->minimum || value > option->maximum)) {
        return std::unexpected(LuauError{"Control value out of range"});
    }

    const auto callback = rt.option_callbacks.find(option->id);
    if (callback == rt.option_callbacks.end()) return Str{};
    auto* state = m_impl->l;
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle) {
        lua_pushboolean(state, value != 0);
    } else if (option->Editable()) {
        lua_pushinteger(state, value);
    }
    const int rc = m_impl->CallLuaRef(mod_id, callback->second, option->Editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

} // namespace sim
